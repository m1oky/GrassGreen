#ifndef GRASS_SYNTAX_H
#define GRASS_SYNTAX_H

#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <sstream>
#include <memory>

#include "vm/GrassArena.h"
#include "frontend/GrassDiagnostic.h"

// Глобальная арена для строк VM (определяется один раз в grassc.cpp)
extern GrassArena g_vm_arena;

// 1. НАБОР ДВОИЧНЫХ ИНСТРУКЦИЙ (OPCODES)
enum OpCode : uint8_t {
    OP_HALT          = 0x00,
    OP_CONST_NUM     = 0x01,
    OP_CONST_STR     = 0x02,
    OP_LOAD_VAR      = 0x03,
    OP_STORE_VAR     = 0x04,
    OP_POP           = 0x05,
    OP_DEF_VAR       = 0x06,
    OP_NOP           = 0x0E,

    OP_ADD           = 0x10,
    OP_SUB           = 0x11,
    OP_MUL           = 0x12,
    OP_DIV           = 0x13,
    OP_NEG           = 0x14,
    OP_MOD           = 0x15,
    OP_BIT_AND       = 0x16,
    OP_BIT_OR        = 0x17,
    OP_BIT_XOR       = 0x18,
    OP_BIT_NOT       = 0x19,
    OP_BIT_SHL       = 0x1A,
    OP_BIT_SHR       = 0x1B,

    OP_CMP_EQ        = 0x20,
    OP_CMP_NEQ       = 0x21,
    OP_CMP_LT        = 0x22,
    OP_CMP_GT        = 0x23,
    OP_CMP_LTE       = 0x24,
    OP_CMP_GTE       = 0x25,
    OP_AND           = 0x26,
    OP_OR            = 0x27,
    OP_NOT           = 0x28,

    OP_JMP           = 0x30,
    OP_JMP_IF_FALSE  = 0x31,
    OP_CALL_FUNC     = 0x32,
    OP_RET           = 0x33,

    OP_LOG           = 0x40,
    OP_LOG_EMPTY     = 0x41,
    OP_WAIT          = 0x42,
    OP_ASK           = 0x43,
    OP_PRINT_RAW     = 0x44,

    OP_CALL_BUILTIN  = 0x50,
    OP_LOAD_DB       = 0x60,
    OP_START_WEB     = 0x61,

    OP_UI_INIT       = 0x70,
    OP_UI_ADD_ELEM   = 0x71,
    OP_UI_SHOW       = 0x72,
    OP_UI_CMD        = 0x73,

    OP_NEW_ARRAY     = 0x80,
    OP_GET_INDEX     = 0x81,
    OP_SET_INDEX     = 0x82,
    OP_ARRAY_PUSH    = 0x83,
    OP_ARRAY_POP     = 0x84,
    OP_NEW_STRUCT    = 0x85,
    OP_GET_FIELD     = 0x86,
    OP_SET_FIELD     = 0x87,
    OP_ADDR_VAR      = 0x88,
    OP_DEREF         = 0x89,
    OP_STORE_DEREF   = 0x8A,
    OP_ADDR_INDEX    = 0x8B,
    OP_ADDR_FIELD    = 0x8C,

    // ── Фьюз-инструкции и оптимизации (Bytecode Optimizer) ──
    OP_ADD_CONST     = 0x90,
    OP_SUB_CONST     = 0x91,
    OP_MUL_CONST     = 0x92,
    OP_DIV_CONST     = 0x93,
    OP_INC_VAR       = 0x94,
    OP_DEC_VAR       = 0x95,

    // ── Многопоточность (Multithreading & Async) ──
    OP_THREAD_SPAWN  = 0xA0,
    OP_ASYNC_SPAWN   = 0xA1,

    OP_JUMP          = 0xF0,
    OP_CALL_USER     = 0xF1,
    OP_PARAM_PROLOGUE = 0xF2,
    OP_PARAM_EPILOGUE = 0xF3
};

// 2. УНИВЕРСАЛЬНЫЙ ТИП ДАННЫХ ВМ (GRASS VALUE) — NaN-boxing (8 байт)
//
// Схема кодирования IEEE 754 NaN:
//   Обычный double:  любые 64 бит, НЕ попадающие в наши теги
//   QNAN   = 0x7FFC000000000000  (13 старших бит = quiet NaN marker)
//   STRUCT = 0x7FFB... | ptr48
//   NIL    = 0x7FFC... | 0
//   ARRAY  = 0x7FFD... | ptr48
//   BOOL   = 0x7FFE... | (0 или 1)
//   STR    = 0x7FFF... | ptr48
//
struct GrassArray;
struct GrassStructDef;
struct GrassStructInstance;
struct GrassVMPtr;

struct GrassValue {
    uint64_t bits;

    // ── Константы NaN-boxing ──
    static constexpr uint64_t TAG_PTR    = 0x7FFA000000000000ULL;
    static constexpr uint64_t QNAN       = 0x7FFC000000000000ULL;
    static constexpr uint64_t TAG_STRUCT = 0x7FFB000000000000ULL;
    static constexpr uint64_t TAG_NIL    = 0x7FFC000000000000ULL;
    static constexpr uint64_t TAG_ARRAY  = 0x7FFD000000000000ULL;
    static constexpr uint64_t TAG_BOOL   = 0x7FFE000000000000ULL;
    static constexpr uint64_t TAG_STR    = 0x7FFF000000000000ULL;
    static constexpr uint64_t PTR_MASK   = 0x0000FFFFFFFFFFFFULL; // 48-бит указатель

    // ── Конструктор (nil по умолчанию) ──
    GrassValue() : bits(TAG_NIL) {}

    // ── Фабрики ──
    static GrassValue Ptr(GrassVMPtr* p) {
        GrassValue g;
        g.bits = TAG_PTR | ((uint64_t)(uintptr_t)p & PTR_MASK);
        return g;
    }
    static GrassValue Num(double v) {
        GrassValue g;
        std::memcpy(&g.bits, &v, 8);
        return g;
    }

    static GrassValue Str(const std::string& s) {
        GrassValue g;
        char* p = g_vm_arena.alloc_string(s.c_str(), s.size());
        g.bits = TAG_STR | ((uint64_t)(uintptr_t)p & PTR_MASK);
        return g;
    }

    static GrassValue Nil() {
        GrassValue g;
        g.bits = TAG_NIL;
        return g;
    }

    static GrassValue Bool(bool b) {
        GrassValue g;
        g.bits = TAG_BOOL | (b ? 1ULL : 0ULL);
        return g;
    }

    static GrassValue Array(GrassArray* a) {
        GrassValue g;
        g.bits = TAG_ARRAY | ((uint64_t)(uintptr_t)a & PTR_MASK);
        return g;
    }

    static GrassValue Struct(GrassStructInstance* s) {
        GrassValue g;
        g.bits = TAG_STRUCT | ((uint64_t)(uintptr_t)s & PTR_MASK);
        return g;
    }

    // ── Инспекция типа ──
    bool is_nil()    const { return bits == TAG_NIL; }
    bool is_ptr()    const { return (bits & 0xFFFF000000000000ULL) == TAG_PTR; }
    bool is_str()    const { return (bits & 0xFFFF000000000000ULL) == TAG_STR; }
    bool is_string() const { return is_str(); }
    bool is_bool()   const { return (bits & 0xFFFF000000000000ULL) == TAG_BOOL; }
    bool is_array()  const { return (bits & 0xFFFF000000000000ULL) == TAG_ARRAY; }
    bool is_struct() const { return (bits & 0xFFFF000000000000ULL) == TAG_STRUCT; }
    bool is_num()    const {
        uint64_t t = bits & 0xFFFF000000000000ULL;
        return t != TAG_PTR && t != TAG_NIL && t != TAG_BOOL && t != TAG_STR && t != TAG_ARRAY && t != TAG_STRUCT;
    }
    bool isNumeric() const {
        if (is_num()) return true;
        if (is_str()) {
            const char* s = asCStr();
            if (!s || !*s) return false;
            if ((unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) s += 3;
            while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
            if (!*s) return false;
            char* end = nullptr;
            (void)std::strtod(s, &end);
            if (end == s) return false;
            while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') end++;
            return *end == '\0';
        }
        return false;
    }

    // ── Извлечение значений ──
    const char* asCStr() const {
        return (const char*)(uintptr_t)(bits & PTR_MASK);
    }

    GrassArray* asArray() const {
        return (GrassArray*)(uintptr_t)(bits & PTR_MASK);
    }

    GrassStructInstance* asStruct() const {
        return (GrassStructInstance*)(uintptr_t)(bits & PTR_MASK);
    }

    GrassVMPtr* asPtr() const {
        return (GrassVMPtr*)(uintptr_t)(bits & PTR_MASK);
    }

    double toNumber() const {
        if (is_str()) {
            const char* s = asCStr();
            if (!s || !*s) return 0.0;
            if ((unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) s += 3;
            while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
            char* end = nullptr;
            double v = std::strtod(s, &end);
            return (end != s) ? v : 0.0;
        }
        if (is_bool()) return (bits & 1) ? 1.0 : 0.0;
        if (is_ptr()) return (double)(uintptr_t)asPtr();
        if (is_nil() || is_array() || is_struct()) return 0.0;
        double d;
        std::memcpy(&d, &bits, 8);
        return d;
    }

    std::string toString() const;
    bool isTruthy() const;
};

struct GrassVMPtr {
    GrassValue* cell = nullptr;
    std::vector<GrassValue>* vec = nullptr;
    int64_t vec_idx = 0;
    uint8_t* raw = nullptr;
    size_t raw_size = 0;
    int64_t raw_off = 0;
    GrassStructInstance* struct_inst = nullptr;
    int64_t elem_size = 8;
    bool is_scalar_u8 = false;
    uint8_t scalar_kind = 0; // 0=raw/byte, 1=U8, 2=U16, 3=U32, 4=INT, 5=FLOAT, 6=DOUBLE, 7=U64, 8=BOOL, 9=STRING
};

// ── Определение структур и массивов GrassGreen 4.0 ──
struct GrassArray {
    std::vector<GrassValue> elements;
    bool is_vec = false;
    size_t vec_capacity = 0;
};

enum class GrassFieldType {
    U8,
    U16,
    U32,
    U64,
    INT,
    FLOAT,
    DOUBLE,
    BOOL,
    STRING,
    VALUE
};

struct GrassFieldDef {
    std::string name;
    GrassFieldType type;
    size_t offset;
    size_t size;
    size_t alignment;
    std::string struct_name;
};

struct GrassStructDef {
    std::string name;
    std::vector<GrassFieldDef> fields;
    std::unordered_map<std::string, size_t> field_indices;
    std::vector<std::string> methods;
    size_t total_size = 0;
    size_t alignment = 1;
    bool has_destructor = false;
    bool is_packed = false;
};

struct GrassStructInstance {
    GrassStructDef* def = nullptr;
    uint8_t* data = nullptr; // память в g_vm_arena
};

inline std::string GrassValue::toString() const {
    if (is_str()) {
        const char* s = asCStr();
        return s ? std::string(s) : std::string();
    }
    if (is_nil())  return "nil";
    if (is_bool()) return (bits & 1) ? "true" : "false";
    if (is_array()) {
        GrassArray* arr = asArray();
        if (!arr) return "[]";
        std::string res = "[";
        for (size_t i = 0; i < arr->elements.size(); ++i) {
            if (i > 0) res += ", ";
            res += arr->elements[i].toString();
        }
        res += "]";
        return res;
    }
    if (is_ptr()) {
        GrassVMPtr* p = asPtr();
        if (!p) return "0x0";
        std::ostringstream ss;
        ss << "0x" << std::hex << (uintptr_t)p;
        return ss.str();
    }
    if (is_struct()) {
        GrassStructInstance* st = asStruct();
        if (!st || !st->def) return "{struct}";
        return "{" + st->def->name + "}";
    }
    double d;
    std::memcpy(&d, &bits, 8);
    if (std::floor(d) == d && std::fabs(d) < 1e15) {
        return std::to_string((long long)d);
    }
    std::ostringstream ss;
    ss << d;
    return ss.str();
}

inline bool GrassValue::isTruthy() const {
    if (is_nil())  return false;
    if (is_ptr())  return asPtr() != nullptr;
    if (is_bool()) return (bits & 1) != 0;
    if (is_array()) {
        GrassArray* arr = asArray();
        return arr && !arr->elements.empty();
    }
    if (is_struct()) return asStruct() != nullptr;
    if (is_str()) {
        const char* s = asCStr();
        if (!s || !*s) return false;
        if (s[0] == '0' && s[1] == '\0') return false;
        // "false"
        if (s[0]=='f'&&s[1]=='a'&&s[2]=='l'&&s[3]=='s'&&s[4]=='e'&&s[5]=='\0') return false;
        return true;
    }
    return toNumber() != 0.0;
}

extern std::unordered_map<std::string, GrassStructDef> g_struct_registry;

// 3. ТОКЕНЫ И ЛЕКСЕР
enum GrassTokenKind {
    TOK_EOF,
    TOK_IDENT,
    TOK_NUMBER,
    TOK_STRING,
    TOK_LIB,
    TOK_LBRACE,
    TOK_RBRACE,
    TOK_LPAREN,
    TOK_RPAREN,
    TOK_LBRACKET,
    TOK_RBRACKET,
    TOK_COMMA,
    TOK_SEMI,
    TOK_ASSIGN,
    TOK_PLUS_ASSIGN,
    TOK_MINUS_ASSIGN,
    TOK_MUL_ASSIGN,
    TOK_DIV_ASSIGN,
    TOK_INC,
    TOK_DEC,
    TOK_PLUS,
    TOK_MINUS,
    TOK_STAR,
    TOK_SLASH,
    TOK_MOD,
    TOK_EQ,
    TOK_NEQ,
    TOK_LT,
    TOK_GT,
    TOK_LTE,
    TOK_GTE,
    TOK_AND,
    TOK_OR,
    TOK_NOT,
    TOK_SHL,
    TOK_SHR,
    TOK_DOT,
    TOK_ELLIPSIS,
    TOK_COLON,
    TOK_AMP,
    TOK_PIPE,
    TOK_CARET,
    TOK_TILDE,
    TOK_COLON_COLON,
    TOK_ARROW,
    TOK_NAMESPACE,
    TOK_USING,
    TOK_AS,
    TOK_SIZEOF,
    TOK_NULLPTR,
    TOK_UNKNOWN
};

using SyntaxDiagnostic = Diagnostic;

struct GrassToken {
    GrassTokenKind kind;
    std::string text;
    double num_val;
    SourceSpan span;

    GrassToken(GrassTokenKind k = TOK_EOF, const std::string& t = "", double n = 0.0,
               const SourceSpan& sp = SourceSpan())
        : kind(k), text(t), num_val(n), span(sp) {}

    GrassToken(GrassTokenKind k, const std::string& t, double n, int l, int c, const std::string& f = "")
        : kind(k), text(t), num_val(n),
          span(f.empty() ? 0 : SourceManager::global().registerFile(f),
               static_cast<uint32_t>(l > 0 ? l : 1),
               static_cast<uint32_t>(c > 0 ? c : 1),
               static_cast<uint32_t>(c > 0 ? c : 1) + static_cast<uint32_t>(DiagnosticEngine::countUtf8Codepoints(t))) {}

    SourceLocation loc(const std::string& fname = "") const {
        return SourceLocation(span, fname);
    }
};

class Lexer {
    std::string src;
    std::string filename;
    SourceManager* sm_ = nullptr;
    DiagnosticEngine* diag_ = nullptr;
    bool lang_ru_ = false;
    uint32_t file_id_ = 0;
    size_t pos = 0;
    uint32_t line = 1;
    uint32_t col = 1;
    size_t line_start_pos = 0;
    bool at_line_start = true;
    std::vector<Diagnostic> diagnostics_;

    static bool isIdentStart(unsigned char c);
    static bool isIdentCont(unsigned char c);
    void advanceTo(size_t target_pos);
    void reportLexError(const std::string& code, const SourceSpan& sp,
                        const std::string& msg_ru, const std::string& msg_en,
                        const std::string& hint_ru = "", const std::string& hint_en = "");

public:
    explicit Lexer(const std::string& source, const std::string& fname = "",
                   SourceManager* sm = nullptr, DiagnosticEngine* diag = nullptr, bool lang_ru = false);
    void setLangRu(bool ru) { lang_ru_ = ru; }
    void setDiagnosticEngine(DiagnosticEngine* diag) { diag_ = diag; }
    uint32_t fileId() const { return file_id_; }
    const std::vector<Diagnostic>& getDiagnostics() const { return diagnostics_; }
    std::vector<GrassToken> tokenize();
};

struct StringInterpPart {
    bool is_expr = false;
    std::string text;
    std::vector<GrassToken> expr_tokens;
};

template <typename IsKnownFn>
inline bool splitInterpolatedString(const std::string& src, IsKnownFn&& is_known_ident,
                                    std::vector<StringInterpPart>& out_parts) {
    out_parts.clear();
    if (src.find('{') == std::string::npos) return false;
    auto is_ident_builtin = [](const std::string& id) {
        return id == "true" || id == "false" || id == "null" || id == "nullptr" ||
               id == "to_str" || id == "to_string" || id == "to_num" ||
               id == "len" || id == "str_len" || id == "abs" || id == "min" ||
               id == "max" || id == "round" || id == "floor" || id == "ceil" ||
               id == "sqrt" || id == "sin" || id == "cos" ||
               id == "upper" || id == "lower" || id == "trim" || id == "substr";
    };
    bool has_interp = false;
    std::string lit_accum;
    size_t i = 0;
    while (i < src.size()) {
        if (src[i] == '{') {
            size_t j = i + 1;
            int depth = 1;
            bool in_sq = false, in_dq = false, esc = false;
            while (j < src.size() && depth > 0) {
                char ch = src[j];
                if (esc) { esc = false; ++j; continue; }
                if ((in_sq || in_dq) && ch == '\\') { esc = true; ++j; continue; }
                if (!in_sq && ch == '"') in_dq = !in_dq;
                else if (!in_dq && ch == '\'') in_sq = !in_sq;
                else if (!in_sq && !in_dq) {
                    if (ch == '{') depth++;
                    else if (ch == '}') {
                        depth--;
                        if (depth == 0) break;
                    }
                }
                ++j;
            }
            if (depth == 0 && j > i + 1) {
                std::string inner = src.substr(i + 1, j - (i + 1));
                Lexer lx(inner);
                auto raw_toks = lx.tokenize();
                std::vector<GrassToken> etoks;
                for (auto& tk : raw_toks) {
                    if (tk.kind != TOK_EOF) etoks.push_back(std::move(tk));
                }
                bool valid_expr = !etoks.empty();
                for (size_t k = 0; k < etoks.size() && valid_expr; ++k) {
                    const auto& tk = etoks[k];
                    if (tk.kind == TOK_UNKNOWN || tk.kind == TOK_LBRACE || tk.kind == TOK_RBRACE ||
                        tk.kind == TOK_SEMI) {
                        valid_expr = false;
                        break;
                    }
                    if (tk.kind == TOK_IDENT) {
                        if (k + 1 < etoks.size() && etoks[k + 1].kind == TOK_COLON) {
                            valid_expr = false;
                            break;
                        }
                        if (tk.text == "let" || tk.text == "take" || tk.text == "if" || tk.text == "else" ||
                            tk.text == "for" || tk.text == "while" || tk.text == "return" ||
                            tk.text == "struct" || tk.text == "class" || tk.text == "enum" ||
                            tk.text == "func" || tk.text == "fn" || tk.text == "var") {
                            valid_expr = false;
                            break;
                        }
                        bool is_member = (k > 0 && (etoks[k - 1].kind == TOK_DOT ||
                                                    etoks[k - 1].kind == TOK_COLON_COLON ||
                                                    etoks[k - 1].kind == TOK_ARROW));
                        if (!is_member && !is_ident_builtin(tk.text) && !is_known_ident(tk.text)) {
                            valid_expr = false;
                            break;
                        }
                    }
                }
                if (valid_expr) {
                    if (!lit_accum.empty()) {
                        out_parts.push_back({ false, lit_accum, {} });
                        lit_accum.clear();
                    }
                    out_parts.push_back({ true, inner, std::move(etoks) });
                    has_interp = true;
                    i = j + 1;
                    continue;
                }
            }
            lit_accum += src[i++];
        } else {
            lit_accum += src[i++];
        }
    }
    if (!lit_accum.empty()) {
        out_parts.push_back({ false, lit_accum, {} });
    }
    return has_interp;
}

// 4. КОМПИЛЯТОР СИНТАКСИСА В БАЙТ-КОД (С ПРОВЕРКОЙ БИБЛИОТЕК И INT MAIN)
class BytecodeCompiler {
    std::vector<GrassToken> tokens;
    size_t cur = 0;
    std::string source_filename;
    int loop_counter = 0;
    bool inside_function = false;
    bool is_special_file = false; // Для чистых .gdb или !GrassWeb! файлов
    bool in_stream_io = false;
    int recursion_depth = 0;
    static constexpr int MAX_RECURSION_DEPTH = 256;

    std::unordered_set<std::string> included_libs;
    std::vector<std::vector<size_t>> break_Fixups;
    std::vector<std::vector<size_t>> continue_Fixups;
    std::unordered_map<std::string, uint32_t> func_table;

    struct FunctionContextGuard {
        bool& var;
        bool prev;
        FunctionContextGuard(bool& v, bool newVal) : var(v), prev(v) { var = newVal; }
        ~FunctionContextGuard() { var = prev; }
    };

    struct UserFunction {
        uint32_t entry_ip;
        std::vector<std::string> param_names;
    };
    std::unordered_map<std::string, UserFunction> user_functions;
    std::vector<std::pair<size_t, std::string>> thread_spawn_fixups;
    std::unordered_map<std::string, std::vector<std::string>> struct_methods;
    std::unordered_map<std::string, std::vector<std::string>> method_to_structs;
    std::unordered_map<std::string, std::string> var_struct_types;
    std::string current_struct_context;
    std::vector<std::pair<size_t, std::string>> method_call_fixups;
    std::string current_ns_;
    std::vector<std::string> using_namespaces_;
    std::unordered_map<std::string, std::string> using_symbols_;

    struct VMScopeVar {
        std::string name;
        std::string struct_type;
    };
    struct VMScopeFrame {
        std::vector<VMScopeVar> raii_vars;
        std::vector<std::pair<std::string, std::string>> shadowed_var_types;
        std::vector<std::string> declared_var_types;
    };
    std::vector<VMScopeFrame> vm_scopes_;
    std::vector<size_t> loop_scope_depths_;
    std::vector<size_t> continue_scope_depths_;
    int vm_temp_counter_ = 0;
    std::string current_dtor_struct_;
    std::unordered_map<std::string, bool> dtor_structs_;
    std::unordered_map<std::string, std::string> var_vec_types_;
    std::unordered_map<std::string, std::unordered_map<std::string, int64_t>> enum_types_;
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> struct_field_vecs_;
    std::unordered_map<std::string, std::unordered_set<size_t>> ctor_arities_;
    std::unordered_map<std::string, std::string> extern_c_funcs_;
    std::unordered_set<std::string> extern_c_globals_;
    std::unordered_set<std::string> known_vm_vars_;
    uint8_t last_emitted_op_ = 0;
    bool next_struct_is_packed_ = false;

    bool isVMTypeSpecStart(int offset = 0);
    bool isVMCastAhead(int start_off, int& out_rparen_off);
    std::string parseVMTypeSpec(bool& out_is_ptr, std::string& out_vec_elem);
    size_t vmSizeofType(const std::string& type_name, bool is_ptr) const;

    void pushVMScope();
    void popVMScope(bool emit_cleanups = true);
    void registerVMVarType(const std::string& var_name, const std::string& struct_name);
    void registerVMRAIIVar(const std::string& var_name, const std::string& struct_name);
    void emitVMDtorCall(const std::string& var_name, const std::string& struct_name);
    void emitVMScopesCleanupTo(size_t target_depth);
    void emitVMFieldDtors(const std::string& struct_name);
    bool isVMVecTypeStart(int offset = 0);
    std::string parseVMVecInnerType();
    void emitVMVecElemDtorLoop(const std::string& var_name, const std::string& elem_struct);
    void emitVMVecPopElemDtor(const std::string& var_name, const std::string& elem_struct);

    std::string resolveUserFunc(const std::string& name) const;

    GrassToken& peek(int offset = 0);
    GrassToken advance();
    bool match(GrassTokenKind kind);
    bool matchIdent(const std::string& name);
    bool consume(GrassTokenKind kind, const std::string& error_msg);

    void reportError(int line, const std::string& msg, int col = 1, const std::string& hint = "");
    void reportError(const SourceLocation& loc, const std::string& msg, const std::string& hint = "");
    void reportError(const SourceSpan& span, const std::string& code, const std::string& msg, const std::string& hint = "");
    void synchronize();
    bool requireLib(const std::string& lib_key, const std::string& display_name, const std::string& feature_desc, int line);
    bool requireLib(const std::string& lib_key, const std::string& display_name, const std::string& feature_desc, const SourceSpan& span);
    void checkBuiltinLibraryRequirement(const std::string& fn, int line);
    void checkBuiltinLibraryRequirement(const std::string& fn, const SourceSpan& span);
    DiagnosticEngine* diag_ = nullptr;
    bool lang_ru_ = false;
    std::string tr(const std::string& ru, const std::string& en) const { return lang_ru_ ? ru : en; }

    static bool isTypeOrFuncKeyword(const std::string& s);
    static bool isVarKeyword(const std::string& s);

    void emitByte(uint8_t b);
    void emitU32(uint32_t v);
    void patchU32(size_t offset, uint32_t v);
    void emitDouble(double d);
    void emitString(const std::string& s);
    void emitUICmd(const std::string& cmd_line);
    bool isKnownVMIdent(const std::string& id) const;
    void emitVMTokenSliceExpr(std::vector<GrassToken> expr_tokens);
    void emitVMStringWithInterp(const std::string& s);
    void emitUIWrappedCmd(const std::string& cmd_prefix, const std::vector<GrassToken>& expr_tokens, const std::string& cmd_suffix);

    void parseExpression();
    void parseLogicalOr();
    void parseLogicalAnd();
    void parseBitwiseOr();
    void parseBitwiseXor();
    void parseBitwiseAnd();
    void parseComparison();
    void parseShift();
    void parseTerm();
    void parseFactor();
    void parseUnary();
    void parsePrimary();

    std::string extractParenArgsAsString();
    bool parseSingleGuiDirective();
    void parseWindowBlock();
    void parseBlock();
    void parseStepStatement();
    void parseStatement();
    bool parseStatementHeaderAndOS();
    bool parseStatementUIAndMedia();
    bool parseStatementControlAndVars();
    void parseStructDefinition();
    void parseVirtualStruct();
    void parseVFSBody();

public:
    std::vector<uint8_t> code;
    bool has_error = false;
    bool has_filesystem_struct = false;
    std::vector<SyntaxDiagnostic> diagnostics;

    BytecodeCompiler(const std::vector<GrassToken>& toks, const std::string& fname,
                     DiagnosticEngine* diag = nullptr, bool lang_ru = false);
    void setDiagnosticEngine(DiagnosticEngine* diag) { diag_ = diag; }
    void setLangRu(bool ru) { lang_ru_ = ru; }
    void compileProgram();
    const std::vector<SyntaxDiagnostic>& getDiagnostics() const { return diagnostics; }
};

// ============================================================================
// 5. ABSTRACT SYNTAX TREE (AST) AND PARSER WITH ERROR RECOVERY
// ============================================================================

enum class NodeKind : uint8_t {
    LiteralExpr,
    VariableExpr,
    BinaryExpr,
    UnaryExpr,
    PostfixExpr,
    CallExpr,
    MemberAccessExpr,
    IndexExpr,
    ArrayLiteralExpr,
    AllocExpr,
    FreeExpr,
    CastExpr,
    SizeofExpr,

    ExprStmt,
    VarDeclStmt,
    AssignStmt,
    BlockStmt,
    IfStmt,
    WhileStmt,
    ForStmt,
    ReturnStmt,
    BreakStmt,
    ContinueStmt,
    StreamIOStmt,
    AsmStmt,

    FunctionDecl,
    StructDecl,
    ClassDecl,
    EnumDecl,
    ModuleDecl,
    NamespaceDecl,
    UsingDecl,
    Program
};

enum class RefKind : uint8_t {
    None = 0,
    LValue = 1,
    RValue = 2
};

enum class LinkageKind : uint8_t {
    Default = 0,
    C = 1,
    Cpp = 2
};

struct TypeRef {
    std::string name;
    int pointer_depth = 0;
    bool is_volatile = false;
    bool is_const = false;
    bool is_pointee_const = false;
    RefKind ref_kind = RefKind::None;
    SourceSpan span;

    TypeRef() = default;
    TypeRef(std::string n, int ptr = 0, const SourceSpan& sp = SourceSpan(), bool vol = false,
            bool c = false, bool pt_c = false, RefKind rk = RefKind::None)
        : name(std::move(n)), pointer_depth(ptr), is_volatile(vol), is_const(c),
          is_pointee_const(pt_c), ref_kind(rk), span(sp) {}
};

struct ASTNode {
    NodeKind node_kind;
    SourceSpan span;
    virtual ~ASTNode() = default;
    explicit ASTNode(NodeKind k, const SourceSpan& sp = SourceSpan()) : node_kind(k), span(sp) {}
};

struct ExprAST : public ASTNode {
    mutable std::string inferred_type;
    explicit ExprAST(NodeKind k, const SourceSpan& sp = SourceSpan()) : ASTNode(k, sp) {}
};

enum class LiteralKind {
    Int,
    Float,
    String,
    Bool,
    Nil,
    Nullptr
};

struct LiteralExprAST : public ExprAST {
    LiteralKind lit_kind;
    std::string str_val;
    double num_val = 0.0;
    bool bool_val = false;

    LiteralExprAST(const SourceSpan& sp, int64_t val)
        : ExprAST(NodeKind::LiteralExpr, sp), lit_kind(LiteralKind::Int), str_val(std::to_string(val)), num_val((double)val) {}
    LiteralExprAST(const SourceSpan& sp, double val)
        : ExprAST(NodeKind::LiteralExpr, sp), lit_kind(LiteralKind::Float), str_val(std::to_string(val)), num_val(val) {}
    LiteralExprAST(const SourceSpan& sp, const std::string& val)
        : ExprAST(NodeKind::LiteralExpr, sp), lit_kind(LiteralKind::String), str_val(val) {}
    LiteralExprAST(const SourceSpan& sp, bool val)
        : ExprAST(NodeKind::LiteralExpr, sp), lit_kind(LiteralKind::Bool), bool_val(val), num_val(val ? 1.0 : 0.0) {}
    explicit LiteralExprAST(const SourceSpan& sp)
        : ExprAST(NodeKind::LiteralExpr, sp), lit_kind(LiteralKind::Nil) {}
    LiteralExprAST(const SourceSpan& sp, std::nullptr_t)
        : ExprAST(NodeKind::LiteralExpr, sp), lit_kind(LiteralKind::Nullptr), str_val("nullptr"), num_val(0.0) {}
};

struct CastExprAST : public ExprAST {
    std::string target_type;
    int target_pointer_depth = 0;
    TypeRef target_type_ref;
    std::unique_ptr<ExprAST> expr;
    bool is_c_style = false;

    CastExprAST(const SourceSpan& sp, const std::string& ttype, int ptr_depth, std::unique_ptr<ExprAST> e, bool c_style = false,
                const TypeRef& tref = TypeRef())
        : ExprAST(NodeKind::CastExpr, sp), target_type(ttype), target_pointer_depth(ptr_depth),
          target_type_ref(tref.name.empty() ? TypeRef(ttype, ptr_depth, sp) : tref),
          expr(std::move(e)), is_c_style(c_style) {}
};

struct SizeofExprAST : public ExprAST {
    std::string type_name;
    int pointer_depth = 0;
    TypeRef type_ref;
    std::unique_ptr<ExprAST> expr;

    SizeofExprAST(const SourceSpan& sp, const std::string& tname, int ptr_depth, std::unique_ptr<ExprAST> e = nullptr,
                  const TypeRef& tref = TypeRef())
        : ExprAST(NodeKind::SizeofExpr, sp), type_name(tname), pointer_depth(ptr_depth),
          type_ref(tref.name.empty() && !tname.empty() ? TypeRef(tname, ptr_depth, sp) : tref),
          expr(std::move(e)) {}
};

struct VariableExprAST : public ExprAST {
    std::string name;
    VariableExprAST(const SourceSpan& sp, const std::string& n) : ExprAST(NodeKind::VariableExpr, sp), name(n) {}
};

struct BinaryExprAST : public ExprAST {
    GrassTokenKind op;
    std::string op_str;
    std::unique_ptr<ExprAST> lhs;
    std::unique_ptr<ExprAST> rhs;

    BinaryExprAST(const SourceSpan& sp, GrassTokenKind o, const std::string& os,
                  std::unique_ptr<ExprAST> left, std::unique_ptr<ExprAST> right)
        : ExprAST(NodeKind::BinaryExpr, sp), op(o), op_str(os), lhs(std::move(left)), rhs(std::move(right)) {}
};

struct UnaryExprAST : public ExprAST {
    GrassTokenKind op;
    std::string op_str;
    std::unique_ptr<ExprAST> operand;
    bool is_prefix = true;

    UnaryExprAST(const SourceSpan& sp, GrassTokenKind o, const std::string& os,
                 std::unique_ptr<ExprAST> opnd, bool prefix = true)
        : ExprAST(NodeKind::UnaryExpr, sp), op(o), op_str(os), operand(std::move(opnd)), is_prefix(prefix) {}
};

struct PostfixExprAST : public ExprAST {
    GrassTokenKind op;
    std::string op_str;
    std::unique_ptr<ExprAST> operand;

    PostfixExprAST(const SourceSpan& sp, GrassTokenKind o, const std::string& os,
                   std::unique_ptr<ExprAST> opnd)
        : ExprAST(NodeKind::PostfixExpr, sp), op(o), op_str(os), operand(std::move(opnd)) {}
};

struct CallExprAST : public ExprAST {
    std::string callee;
    std::vector<std::unique_ptr<ExprAST>> args;

    CallExprAST(const SourceSpan& sp, const std::string& name, std::vector<std::unique_ptr<ExprAST>> a)
        : ExprAST(NodeKind::CallExpr, sp), callee(name), args(std::move(a)) {}
};

struct MemberAccessExprAST : public ExprAST {
    std::unique_ptr<ExprAST> object;
    std::string member;
    bool is_arrow = false;
    bool is_method_call = false;
    std::vector<std::unique_ptr<ExprAST>> method_args;

    MemberAccessExprAST(const SourceSpan& sp, std::unique_ptr<ExprAST> obj, const std::string& mem, bool arrow = false)
        : ExprAST(NodeKind::MemberAccessExpr, sp), object(std::move(obj)), member(mem), is_arrow(arrow) {}
};

struct IndexExprAST : public ExprAST {
    std::unique_ptr<ExprAST> target;
    std::unique_ptr<ExprAST> index;

    IndexExprAST(const SourceSpan& sp, std::unique_ptr<ExprAST> t, std::unique_ptr<ExprAST> idx)
        : ExprAST(NodeKind::IndexExpr, sp), target(std::move(t)), index(std::move(idx)) {}
};

struct ArrayLiteralExprAST : public ExprAST {
    std::vector<std::unique_ptr<ExprAST>> elements;

    ArrayLiteralExprAST(const SourceSpan& sp, std::vector<std::unique_ptr<ExprAST>> elems)
        : ExprAST(NodeKind::ArrayLiteralExpr, sp), elements(std::move(elems)) {}
};

struct AllocExprAST : public ExprAST {
    std::string type_name;
    TypeRef type_ref;
    std::unique_ptr<ExprAST> size_expr;
    std::vector<std::unique_ptr<ExprAST>> ctor_args;
    bool is_new = false;

    AllocExprAST(const SourceSpan& sp, const std::string& tname, std::unique_ptr<ExprAST> sz = nullptr,
                 std::vector<std::unique_ptr<ExprAST>> args = {}, bool nw = false,
                 const TypeRef& tref = TypeRef())
        : ExprAST(NodeKind::AllocExpr, sp), type_name(tname),
          type_ref(tref.name.empty() ? TypeRef(tname, 0, sp) : tref),
          size_expr(std::move(sz)), ctor_args(std::move(args)), is_new(nw) {}
};

struct FreeExprAST : public ExprAST {
    std::unique_ptr<ExprAST> target;

    FreeExprAST(const SourceSpan& sp, std::unique_ptr<ExprAST> tgt)
        : ExprAST(NodeKind::FreeExpr, sp), target(std::move(tgt)) {}
};

// Statements
struct StmtAST : public ASTNode {
    explicit StmtAST(NodeKind k, const SourceSpan& sp = SourceSpan()) : ASTNode(k, sp) {}
};

struct ExprStmtAST : public StmtAST {
    std::unique_ptr<ExprAST> expr;

    ExprStmtAST(const SourceSpan& sp, std::unique_ptr<ExprAST> e)
        : StmtAST(NodeKind::ExprStmt, sp), expr(std::move(e)) {}
};

struct VarDeclStmtAST : public StmtAST {
    std::string type_name;
    std::string var_name;
    int pointer_depth = 0;
    TypeRef type_ref;
    bool is_const = false;
    bool is_volatile = false;
    bool is_extern_c = false;
    bool is_export_c = false;
    bool is_extern_cpp = false;
    bool is_export_cpp = false;
    std::unique_ptr<ExprAST> init_expr;
    bool is_direct_ctor = false;
    std::vector<std::unique_ptr<ExprAST>> ctor_args;
    mutable std::string inferred_type;

    VarDeclStmtAST(const SourceSpan& sp, const std::string& tname, const std::string& vname,
                   int ptr_depth = 0, bool c = false, std::unique_ptr<ExprAST> init = nullptr,
                   bool direct_ctor = false, std::vector<std::unique_ptr<ExprAST>> cargs = {},
                   const TypeRef& tref = TypeRef())
        : StmtAST(NodeKind::VarDeclStmt, sp), type_name(tname), var_name(vname), pointer_depth(ptr_depth),
          type_ref(tref.name.empty() ? TypeRef(tname, ptr_depth, sp) : tref),
          is_const(c), is_volatile(tref.is_volatile),
          init_expr(std::move(init)), is_direct_ctor(direct_ctor), ctor_args(std::move(cargs)) {}
};

struct AssignStmtAST : public StmtAST {
    std::unique_ptr<ExprAST> target;
    GrassTokenKind op;
    std::string op_str;
    std::unique_ptr<ExprAST> value;

    AssignStmtAST(const SourceSpan& sp, std::unique_ptr<ExprAST> tgt, GrassTokenKind o, const std::string& os, std::unique_ptr<ExprAST> val)
        : StmtAST(NodeKind::AssignStmt, sp), target(std::move(tgt)), op(o), op_str(os), value(std::move(val)) {}
};

struct BlockStmtAST : public StmtAST {
    std::vector<std::unique_ptr<StmtAST>> statements;

    BlockStmtAST(const SourceSpan& sp, std::vector<std::unique_ptr<StmtAST>> stmts = {})
        : StmtAST(NodeKind::BlockStmt, sp), statements(std::move(stmts)) {}
};

struct IfStmtAST : public StmtAST {
    std::unique_ptr<ExprAST> condition;
    std::unique_ptr<StmtAST> then_branch;
    std::unique_ptr<StmtAST> else_branch;

    IfStmtAST(const SourceSpan& sp, std::unique_ptr<ExprAST> cond,
              std::unique_ptr<StmtAST> then_b, std::unique_ptr<StmtAST> else_b = nullptr)
        : StmtAST(NodeKind::IfStmt, sp), condition(std::move(cond)), then_branch(std::move(then_b)), else_branch(std::move(else_b)) {}
};

struct WhileStmtAST : public StmtAST {
    std::unique_ptr<ExprAST> condition;
    std::unique_ptr<StmtAST> body;

    WhileStmtAST(const SourceSpan& sp, std::unique_ptr<ExprAST> cond, std::unique_ptr<StmtAST> b)
        : StmtAST(NodeKind::WhileStmt, sp), condition(std::move(cond)), body(std::move(b)) {}
};

struct ForStmtAST : public StmtAST {
    std::unique_ptr<StmtAST> init;
    std::unique_ptr<ExprAST> condition;
    std::unique_ptr<StmtAST> step;
    std::unique_ptr<StmtAST> body;

    ForStmtAST(const SourceSpan& sp, std::unique_ptr<StmtAST> i, std::unique_ptr<ExprAST> cond,
               std::unique_ptr<StmtAST> s, std::unique_ptr<StmtAST> b)
        : StmtAST(NodeKind::ForStmt, sp), init(std::move(i)), condition(std::move(cond)), step(std::move(s)), body(std::move(b)) {}
};

struct ReturnStmtAST : public StmtAST {
    std::unique_ptr<ExprAST> value;

    ReturnStmtAST(const SourceSpan& sp, std::unique_ptr<ExprAST> val = nullptr)
        : StmtAST(NodeKind::ReturnStmt, sp), value(std::move(val)) {}
};

struct BreakStmtAST : public StmtAST {
    explicit BreakStmtAST(const SourceSpan& sp) : StmtAST(NodeKind::BreakStmt, sp) {}
};

struct ContinueStmtAST : public StmtAST {
    explicit ContinueStmtAST(const SourceSpan& sp) : StmtAST(NodeKind::ContinueStmt, sp) {}
};

struct StreamIOStmtAST : public StmtAST {
    bool is_output = true;
    std::vector<std::unique_ptr<ExprAST>> operands;

    StreamIOStmtAST(const SourceSpan& sp, bool out, std::vector<std::unique_ptr<ExprAST>> ops)
        : StmtAST(NodeKind::StreamIOStmt, sp), is_output(out), operands(std::move(ops)) {}
};

struct AsmStmtAST : public StmtAST {
    std::vector<std::string> instructions;
    bool has_string_lines = false;

    AsmStmtAST(const SourceSpan& sp, std::vector<std::string> instrs, bool str_lines = false)
        : StmtAST(NodeKind::AsmStmt, sp), instructions(std::move(instrs)), has_string_lines(str_lines) {}
};

// Declarations
struct ParamDecl {
    std::string type_name;
    std::string name;
    int pointer_depth = 0;
    TypeRef type_ref;
    SourceSpan span;

    ParamDecl(const std::string& t, const std::string& n, int ptr, const SourceSpan& sp,
              const TypeRef& tref = TypeRef())
        : type_name(t), name(n), pointer_depth(ptr),
          type_ref(tref.name.empty() ? TypeRef(t, ptr, sp) : tref), span(sp) {}
};

enum class AccessLevel : uint8_t {
    Default,
    Public,
    Private,
    Protected
};

struct FieldDecl {
    std::string type_name;
    std::string name;
    int pointer_depth = 0;
    TypeRef type_ref;
    SourceSpan span;
    AccessLevel access = AccessLevel::Default;
    bool is_final = false;
    bool is_static = false;

    FieldDecl(const std::string& t, const std::string& n, int ptr, const SourceSpan& sp,
              AccessLevel acc = AccessLevel::Default, bool fin = false, bool st = false,
              const TypeRef& tref = TypeRef())
        : type_name(t), name(n), pointer_depth(ptr),
          type_ref(tref.name.empty() ? TypeRef(t, ptr, sp) : tref),
          span(sp), access(acc), is_final(fin), is_static(st) {}
};

struct DeclAST : public ASTNode {
    explicit DeclAST(NodeKind k, const SourceSpan& sp = SourceSpan()) : ASTNode(k, sp) {}
};

struct MemberInitAST {
    std::string member_name;
    std::vector<std::unique_ptr<ExprAST>> args;
    SourceSpan span;
};

struct FunctionDeclAST : public DeclAST {
    std::string return_type;
    int return_pointer_depth = 0;
    TypeRef return_type_ref;
    std::string name;
    std::vector<ParamDecl> params;
    std::unique_ptr<BlockStmtAST> body;
    bool is_method = false;
    bool is_virtual = false;
    bool is_destructor = false;
    bool is_constructor = false;
    bool is_final = false;
    bool is_override = false;
    bool is_static = false;
    bool is_extern_c = false;
    bool is_export_c = false;
    bool is_extern_cpp = false;
    bool is_export_cpp = false;
    bool is_const_method = false;
    bool is_variadic = false;
    AccessLevel access = AccessLevel::Default;
    std::vector<MemberInitAST> member_inits;

    FunctionDeclAST(const SourceSpan& sp, const std::string& ret_type, int ret_ptr,
                    const std::string& n, std::vector<ParamDecl> p,
                    std::unique_ptr<BlockStmtAST> b, bool method = false, bool virt = false,
                    bool dtor = false, bool ctor = false, AccessLevel acc = AccessLevel::Default,
                    const TypeRef& ret_tref = TypeRef())
        : DeclAST(NodeKind::FunctionDecl, sp), return_type(ret_type), return_pointer_depth(ret_ptr),
          return_type_ref(ret_tref.name.empty() ? TypeRef(ret_type, ret_ptr, sp) : ret_tref),
          name(n), params(std::move(p)), body(std::move(b)),
          is_method(method), is_virtual(virt), is_destructor(dtor), is_constructor(ctor), access(acc) {}
};

struct EnumEntryAST {
    std::string name;
    int64_t value = 0;
    SourceSpan span;
};

struct EnumDeclAST : public DeclAST {
    std::string name;
    bool is_scoped = false;
    std::vector<EnumEntryAST> entries;

    EnumDeclAST(const SourceSpan& sp, const std::string& n, bool scoped, std::vector<EnumEntryAST> e)
        : DeclAST(NodeKind::EnumDecl, sp), name(n), is_scoped(scoped), entries(std::move(e)) {}
};

struct StructDeclAST : public DeclAST {
    std::string name;
    bool is_packed = false;
    bool is_extern_c = false;
    bool is_export_c = false;
    bool is_extern_cpp = false;
    bool is_export_cpp = false;
    std::vector<FieldDecl> fields;
    std::vector<std::unique_ptr<FunctionDeclAST>> methods;

    StructDeclAST(const SourceSpan& sp, const std::string& n,
                  std::vector<FieldDecl> f, std::vector<std::unique_ptr<FunctionDeclAST>> m,
                  bool packed = false)
        : DeclAST(NodeKind::StructDecl, sp), name(n), is_packed(packed), fields(std::move(f)), methods(std::move(m)) {}
};

struct ClassDeclAST : public DeclAST {
    std::string name;
    std::string base_class;
    bool is_extern_c = false;
    bool is_export_c = false;
    bool is_extern_cpp = false;
    bool is_export_cpp = false;
    std::vector<FieldDecl> fields;
    std::vector<std::unique_ptr<FunctionDeclAST>> methods;

    ClassDeclAST(const SourceSpan& sp, const std::string& n, const std::string& base,
                 std::vector<FieldDecl> f, std::vector<std::unique_ptr<FunctionDeclAST>> m)
        : DeclAST(NodeKind::ClassDecl, sp), name(n), base_class(base), fields(std::move(f)), methods(std::move(m)) {}
};

struct ModuleDeclAST : public DeclAST {
    std::string name;
    std::vector<std::unique_ptr<FunctionDeclAST>> functions;
    std::vector<std::unique_ptr<StructDeclAST>> structs;
    std::vector<std::unique_ptr<ClassDeclAST>> classes;
    std::vector<std::unique_ptr<EnumDeclAST>> enums;

    ModuleDeclAST(const SourceSpan& sp, const std::string& n)
        : DeclAST(NodeKind::ModuleDecl, sp), name(n) {}
};

struct NamespaceDeclAST : public DeclAST {
    std::string name;
    std::vector<std::unique_ptr<DeclAST>> declarations;
    std::vector<std::unique_ptr<StmtAST>> statements;

    NamespaceDeclAST(const SourceSpan& sp, const std::string& n,
                     std::vector<std::unique_ptr<DeclAST>> d,
                     std::vector<std::unique_ptr<StmtAST>> s = {})
        : DeclAST(NodeKind::NamespaceDecl, sp), name(n), declarations(std::move(d)), statements(std::move(s)) {}
};

struct UsingDeclAST : public DeclAST {
    std::string path;
    bool is_namespace = true;

    UsingDeclAST(const SourceSpan& sp, const std::string& p, bool ns)
        : DeclAST(NodeKind::UsingDecl, sp), path(p), is_namespace(ns) {}
};

struct ProgramAST : public ASTNode {
    std::vector<std::string> included_libs;
    std::vector<std::unique_ptr<DeclAST>> declarations;
    std::vector<std::unique_ptr<StmtAST>> statements;
    std::vector<SyntaxDiagnostic> diagnostics;
    bool is_strict = false;
    bool uses_vdpp = false;

    explicit ProgramAST(const SourceSpan& sp = SourceSpan()) : ASTNode(NodeKind::Program, sp) {}
};

// ============================================================================
// PARSER WITH ERROR RECOVERY
// ============================================================================

class GrassParser {
private:
    std::vector<GrassToken> tokens;
    size_t cur = 0;
    std::string filename;
    SourceManager* sm_ = nullptr;
    DiagnosticEngine* diag_ = nullptr;
    bool lang_ru_ = false;
    std::vector<SyntaxDiagnostic> diagnostics;
    std::unordered_set<std::string> custom_types;
    std::unordered_set<std::string> enum_types;
    int error_count = 0;
    int parser_depth_ = 0;
    int pending_gt_count_ = 0;
    static constexpr int MAX_ERRORS = 100;
    static constexpr int MAX_PARSER_DEPTH = 512;

    const GrassToken& peek(int offset = 0) const;
    GrassToken advance();
    bool match(GrassTokenKind kind);
    bool matchIdent(const std::string& name);
    bool check(GrassTokenKind kind) const;
    bool checkIdent(const std::string& name) const;
    bool isAtEnd() const;

    std::string tr(const std::string& ru, const std::string& en) const { return lang_ru_ ? ru : en; }
    SourceSpan missingTokenSpanAfterPrev() const;
    bool isSyncBoundaryOnNewLine() const;
    void reportError(const SourceSpan& span, const std::string& code, const std::string& msg, const std::string& hint = "");
    void reportError(const SourceLocation& loc, const std::string& msg, const std::string& hint = "");
    void synchronize();

    // Expressions
    std::unique_ptr<ExprAST> parseExpression();
    std::unique_ptr<ExprAST> parseAssignment();
    std::unique_ptr<ExprAST> parseLogicalOr();
    std::unique_ptr<ExprAST> parseLogicalAnd();
    std::unique_ptr<ExprAST> parseBitwiseOr();
    std::unique_ptr<ExprAST> parseBitwiseXor();
    std::unique_ptr<ExprAST> parseBitwiseAnd();
    std::unique_ptr<ExprAST> parseEquality();
    std::unique_ptr<ExprAST> parseRelational();
    std::unique_ptr<ExprAST> parseShift();
    std::unique_ptr<ExprAST> parseAdditive();
    std::unique_ptr<ExprAST> parseMultiplicative();
    std::unique_ptr<ExprAST> parseUnary();
    std::unique_ptr<ExprAST> parsePostfix();
    std::unique_ptr<ExprAST> parsePrimary();

    // Statements & Declarations
    std::unique_ptr<StmtAST> parseStatement();
    std::unique_ptr<BlockStmtAST> parseBlock();
    bool isUIDSLBlockStart() const;
    std::unique_ptr<StmtAST> parseUIDSLBlock(bool is_window);
    std::unique_ptr<StmtAST> parseVarDecl(const std::string& type_name, int ptr_depth, bool is_const,
                                          const SourceSpan& start_span = SourceSpan(),
                                          const TypeRef& tref = TypeRef());
    std::unique_ptr<StmtAST> parseIf();
    std::unique_ptr<StmtAST> parseWhile();
    std::unique_ptr<StmtAST> parseFor();
    std::unique_ptr<StmtAST> parseReturn();
    std::unique_ptr<StmtAST> parseStreamIO(bool is_output);

    std::unique_ptr<DeclAST> parseDeclaration();
    std::unique_ptr<FunctionDeclAST> parseFunction(const std::string& ret_type, int ret_ptr, const std::string& name,
                                                   const SourceSpan& decl_start = SourceSpan(),
                                                   const TypeRef& ret_tref = TypeRef());
    std::unique_ptr<FunctionDeclAST> parseConstructor(const std::string& class_name, AccessLevel access);
    std::unique_ptr<StructDeclAST> parseStruct(bool is_packed = false);
    std::unique_ptr<ClassDeclAST> parseClass();
    std::unique_ptr<EnumDeclAST> parseEnum();
    std::unique_ptr<ModuleDeclAST> parseModule();
    std::unique_ptr<NamespaceDeclAST> parseNamespace();
    std::unique_ptr<UsingDeclAST> parseUsing();
    void parseLinkageBlock(bool mod_extern_c, bool mod_export_c, bool mod_extern_cpp, bool mod_export_cpp,
                           std::vector<std::unique_ptr<DeclAST>>& out_decls,
                           std::vector<std::unique_ptr<StmtAST>>& out_stmts);

    bool isTypeName(const std::string& s) const;
    bool isTypeStart(size_t offset = 0) const;
    bool consumeClosingAngle(SourceSpan& end_sp);
    bool isCastTypeAhead(size_t start_off, size_t& out_rparen_off) const;
    bool parseTypeSpec(std::string& out_type, int& out_ptr_depth, TypeRef* out_ref = nullptr);
    static bool isVarKeyword(const std::string& s);

public:
    explicit GrassParser(const std::vector<GrassToken>& toks, const std::string& fname = "",
                         DiagnosticEngine* diag = nullptr, SourceManager* sm = nullptr, bool lang_ru = false);
    void setLangRu(bool ru) { lang_ru_ = ru; }
    void setDiagnosticEngine(DiagnosticEngine* diag) { diag_ = diag; }
    std::unique_ptr<ProgramAST> parseProgram();
    const std::vector<SyntaxDiagnostic>& getDiagnostics() const { return diagnostics; }
    bool hasErrors() const { return !diagnostics.empty(); }
};

#endif // GRASS_SYNTAX_H
