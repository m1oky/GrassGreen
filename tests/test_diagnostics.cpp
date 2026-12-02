#include "frontend/GrassDiagnostic.h"
#include "frontend/GrassSyntax.h"
#include "frontend/GrassImport.h"
#include "frontend/GrassSema.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

GrassArena g_vm_arena(1024 * 1024);
std::unordered_map<std::string, GrassStructDef> g_struct_registry;

namespace GrassKeyboard {
    void set_layout(int) {}
    void set_layout_by_name(const std::string&) {}
}

static int g_passed = 0;
static int g_total = 0;

#define ASSERT_TRUE(cond, msg) \
    do { \
        if (!(cond)) { \
            std::cerr << "[FAIL] Line " << __LINE__ << ": " << (msg) << std::endl; \
            return false; \
        } \
    } while (0)

#define RUN_TEST(fn) \
    do { \
        g_total++; \
        std::cout << "[RUN] " << #fn << "..." << std::flush; \
        if (fn()) { \
            std::cout << " OK" << std::endl; \
            g_passed++; \
        } else { \
            std::cout << " FAILED" << std::endl; \
        } \
    } while (0)

// 1. UTF-8 Cyrillic column tracking in Lexer and SourceSpan
static bool test_utf8_cyrillic_spans() {
    SourceManager sm;
    DiagnosticEngine diag(&sm, true, DiagnosticEngine::ColorMode::Never);

    std::string src =
        "int main() {\n"
        "    string текст = \"привет мир\"; // кириллица\n"
        "    take переменная = текст + неизвестная;\n"
        "}\n";

    Lexer lexer(src, "utf8_test.grass", &sm, &diag, true);
    auto tokens = lexer.tokenize();

    // Find 'неизвестная' on line 3:
    // "    take переменная = текст + неизвестная;"
    // Cols (1-based UTF-8 chars):
    // 1-4: spaces
    // 5-8: take
    // 9: ' '
    // 10-19: переменная (10 chars)
    // 20: ' '
    // 21: '='
    // 22: ' '
    // 23-27: текст (5 chars)
    // 28: ' '
    // 29: '+'
    // 30: ' '
    // 31-41: неизвестная (11 chars -> col_start=31, col_end=42)
    const GrassToken* unk_tok = nullptr;
    for (const auto& t : tokens) {
        if (t.text == "неизвестная") {
            unk_tok = &t;
            break;
        }
    }
    ASSERT_TRUE(unk_tok != nullptr, "Should tokenize Cyrillic identifier");
    ASSERT_TRUE(unk_tok->span.line == 3, "Token should be on line 3");
    ASSERT_TRUE(unk_tok->span.col_start == 31, "col_start should be 31 UTF-8 codepoints, got " + std::to_string(unk_tok->span.col_start));
    ASSERT_TRUE(unk_tok->span.col_end == 42, "col_end should be 42 UTF-8 codepoints, got " + std::to_string(unk_tok->span.col_end));
    ASSERT_TRUE(unk_tok->span.byte_len == 22, "Cyrillic 11 chars should be 22 UTF-8 bytes");

    GrassParser parser(tokens, "utf8_test.grass", &diag, &sm, true);
    auto ast = parser.parseProgram();
    grass::sema::GrassSema sema(&diag, true);
    bool ok = sema.analyze(*ast);
    ASSERT_TRUE(!ok, "Sema should detect undeclared Cyrillic variable");

    std::string rendered = diag.formatAll(false, false);
    // Caret underline must have 30 spaces after "   | " and 11 carets
    std::string expected_carets = "      | " + std::string(30, ' ') + std::string(11, '^');
    ASSERT_TRUE(rendered.find(expected_carets) != std::string::npos,
                "Rendered carets must align with UTF-8 columns:\n" + rendered);
    return true;
}

// 2. AST span merging and TypeRef span
static bool test_ast_span_merging_and_typeref() {
    SourceManager sm;
    DiagnosticEngine diag(&sm, false, DiagnosticEngine::ColorMode::Never);

    std::string src =
        "int main() {\n"
        "    int* ptr = 1 + 2 * 3;\n"
        "    return 0;\n"
        "}\n";

    Lexer lexer(src, "merge.grass", &sm, &diag, false);
    auto tokens = lexer.tokenize();
    GrassParser parser(tokens, "merge.grass", &diag, &sm, false);
    auto ast = parser.parseProgram();
    ASSERT_TRUE(!parser.hasErrors(), "Should parse without errors");
    ASSERT_TRUE(ast->declarations.size() == 1, "Should have main()");

    auto* fn = static_cast<FunctionDeclAST*>(ast->declarations[0].get());
    ASSERT_TRUE(fn->span.line == 1 && fn->span.end_line == 4, "FunctionDecl span should cover lines 1..4");
    ASSERT_TRUE(fn->body != nullptr && fn->body->statements.size() == 2, "Body should have 2 statements");

    auto* vdecl = static_cast<VarDeclStmtAST*>(fn->body->statements[0].get());
    ASSERT_TRUE(vdecl->type_ref.name == "int" && vdecl->type_ref.pointer_depth == 1, "TypeRef should record int*");
    ASSERT_TRUE(vdecl->type_ref.span.line == 2 && vdecl->type_ref.span.col_start == 5 && vdecl->type_ref.span.col_end == 9,
                "TypeRef span should cover 'int*'");
    ASSERT_TRUE(vdecl->init_expr != nullptr, "Init expr must exist");
    // "1 + 2 * 3" starts at col 16 ('1') and ends at col 25 (after '3')
    ASSERT_TRUE(vdecl->init_expr->span.col_start == 16 && vdecl->init_expr->span.col_end == 25,
                "BinaryExpr merged span should cover '1 + 2 * 3'");
    return true;
}

// 3. Russian syntax diagnostic format matching roadmap example [E104]
static bool test_russian_syntax_diagnostic_format() {
    SourceManager sm;
    DiagnosticEngine diag(&sm, true, DiagnosticEngine::ColorMode::Never);

    std::string src =
        "int main() {\n"
        "    take count = 10\n"
        "    return count;\n"
        "}\n";

    Lexer lexer(src, "main.grass", &sm, &diag, true);
    auto tokens = lexer.tokenize();
    GrassParser parser(tokens, "main.grass", &diag, &sm, true);
    auto ast = parser.parseProgram();

    ASSERT_TRUE(diag.hasErrors(), "Should report missing semicolon");
    ASSERT_TRUE(diag.errorCount() == 1, "Should report exactly 1 error without cascading to 'return'");

    std::string out = diag.formatAll(false, false);
    ASSERT_TRUE(out.find("Ошибка синтаксиса [E104] в файле main.grass:2:") != std::string::npos,
                "Header must contain Russian title, [E104], and file:line:col:\n" + out);
    ASSERT_TRUE(out.find("1 | int main() {") != std::string::npos, "Should show previous context line");
    ASSERT_TRUE(out.find("2 |     take count = 10") != std::string::npos, "Should show error line");
    ASSERT_TRUE(out.find("3 |     return count;") != std::string::npos, "Should show next context line");
    ASSERT_TRUE(out.find("^ ожидалась точка с запятой ';'") != std::string::npos, "Should show caret and Russian message:\n" + out);
    ASSERT_TRUE(out.find("\x1b[") == std::string::npos, "ColorMode::Never must emit zero ANSI codes");
    return true;
}

// 4. Error recovery finds multiple errors in one pass
static bool test_multi_error_recovery() {
    SourceManager sm;
    DiagnosticEngine diag(&sm, true, DiagnosticEngine::ColorMode::Never);

    std::string src =
        "int main() {\n"
        "    take x = 10\n"
        "    take y = @;\n"
        "    take z = x + 5\n"
        "    return x + z;\n"
        "}\n";

    Lexer lexer(src, "multi.grass", &sm, &diag, true);
    auto tokens = lexer.tokenize();
    GrassParser parser(tokens, "multi.grass", &diag, &sm, true);
    auto ast = parser.parseProgram();

    ASSERT_TRUE(diag.errorCount() >= 3, "Error recovery must find all 3 syntax errors in one pass, found " + std::to_string(diag.errorCount()));
    return true;
}

// 5. Typo suggestions (Levenshtein) in Sema (vars, functions, struct fields & methods)
static bool test_typo_suggestions() {
    SourceManager sm;
    DiagnosticEngine diag(&sm, true, DiagnosticEngine::ColorMode::Never);

    std::string src =
        "struct Player {\n"
        "    int health;\n"
        "    int get_score() { return 100; }\n"
        "};\n"
        "int compute_total(int a) { return a * 2; }\n"
        "int main() {\n"
        "    take counter = 10;\n"
        "    Player p;\n"
        "    take a = conter + 1;\n"
        "    take b = p.healt;\n"
        "    take c = p.get_scor();\n"
        "    take d = comput_total(5);\n"
        "    return a + b + c + d;\n"
        "}\n";

    Lexer lexer(src, "typos.grass", &sm, &diag, true);
    auto tokens = lexer.tokenize();
    GrassParser parser(tokens, "typos.grass", &diag, &sm, true);
    auto ast = parser.parseProgram();
    ASSERT_TRUE(!parser.hasErrors(), "Test source must parse cleanly");

    grass::sema::GrassSema sema(&diag, true);
    bool ok = sema.analyze(*ast);
    ASSERT_TRUE(!ok, "Sema must detect all 4 typos");
    ASSERT_TRUE(diag.errorCount() == 4, "Should report 4 semantic errors, got " + std::to_string(diag.errorCount()));

    std::string out = diag.formatAll(false, true);
    ASSERT_TRUE(out.find("Возможно, вы имели в виду 'counter'?") != std::string::npos, "Should suggest 'counter':\n" + out);
    ASSERT_TRUE(out.find("Возможно, вы имели в виду 'health'?") != std::string::npos, "Should suggest 'health':\n" + out);
    ASSERT_TRUE(out.find("Возможно, вы имели в виду 'get_score'?") != std::string::npos, "Should suggest 'get_score':\n" + out);
    ASSERT_TRUE(out.find("Возможно, вы имели в виду 'compute_total'?") != std::string::npos, "Should suggest 'compute_total':\n" + out);
    return true;
}

// 6. ANSI colors enabled only when ColorMode::Always
static bool test_ansi_color_output() {
    SourceManager sm;
    DiagnosticEngine diag(&sm, true, DiagnosticEngine::ColorMode::Always);
    uint32_t fid = sm.addFile("color.grass", "int main() {\n    return unknown_var;\n}\n");
    diag.reportError(DiagnosticStage::Semantic, "E201",
                     SourceSpan(fid, 2, 12, 23, 24, 11, 2),
                     "необъявленная переменная 'unknown_var'", "");
    std::string colored = diag.formatAll(true, true);
    std::string plain = diag.formatAll(false, true);
    ASSERT_TRUE(colored.find("\x1b[1;31m") != std::string::npos, "Colored mode must contain ANSI red sequence");
    ASSERT_TRUE(plain.find("\x1b[") == std::string::npos, "Plain mode must not contain ANSI escape codes");
    return true;
}

// 7. Lexer unterminated string & comment diagnostics
static bool test_lexer_diagnostics() {
    SourceManager sm;
    DiagnosticEngine diag(&sm, true, DiagnosticEngine::ColorMode::Never);

    std::string src =
        "int main() {\n"
        "    string s = \"unterminated\n"
        "}\n";
    Lexer lexer(src, "lex_err.grass", &sm, &diag, true);
    auto tokens = lexer.tokenize();
    ASSERT_TRUE(diag.hasErrors(), "Lexer must report unterminated string");
    std::string out = diag.formatAll(false, false);
    ASSERT_TRUE(out.find("[E002]") != std::string::npos, "Must report [E002] for unterminated string:\n" + out);
    return true;
}

// 8. Imported module source stored in SourceManager & diagnosed accurately
static bool test_imported_module_source_manager() {
    namespace fs = std::filesystem;
    fs::path tmp_dir = fs::temp_directory_path() / "grass_diag_import_test";
    std::error_code ec;
    fs::create_directories(tmp_dir, ec);

    fs::path mod_path = tmp_dir / "helper_mod.grass";
    fs::path main_path = tmp_dir / "entry.grass";
    {
        std::ofstream mf(mod_path, std::ios::binary);
        mf << "int helper_fn() {\n"
           << "    take broken_val = undecl_x;\n"
           << "    return 0;\n"
           << "}\n";
    }
    std::string main_src =
        "!helper_mod!\n"
        "int main() {\n"
        "    return helper_fn();\n"
        "}\n";
    {
        std::ofstream ef(main_path, std::ios::binary);
        ef << main_src;
    }

    SourceManager sm;
    DiagnosticEngine diag(&sm, true, DiagnosticEngine::ColorMode::Never);

    Lexer lexer(main_src, main_path.string(), &sm, &diag, true);
    auto tokens = lexer.tokenize();
    GrassImport::ImportStats stats;
    tokens = GrassImport::resolveImports(tokens, main_path.string(), &stats, &sm, &diag, true);
    ASSERT_TRUE(!stats.has_error, "Import should succeed");

    GrassParser parser(tokens, main_path.string(), &diag, &sm, true);
    auto ast = parser.parseProgram();
    ASSERT_TRUE(!parser.hasErrors(), "Parser should succeed");

    grass::sema::GrassSema sema(&diag, true);
    bool ok = sema.analyze(*ast);
    ASSERT_TRUE(!ok, "Sema should detect error inside imported module");

    std::string out = diag.formatAll(false, false);
    fs::remove_all(tmp_dir, ec);

    ASSERT_TRUE(out.find("helper_mod.grass:2:") != std::string::npos,
                "Diagnostic must point to helper_mod.grass:2:\n" + out);
    ASSERT_TRUE(out.find("take broken_val = undecl_x;") != std::string::npos,
                "SourceManager must supply source line from imported module:\n" + out);
    return true;
}

int main() {
    std::cout << "============================================================" << std::endl;
    std::cout << " GrassGreen 5.0 -- SourceSpan & DiagnosticEngine Test Suite " << std::endl;
    std::cout << "============================================================" << std::endl;

    RUN_TEST(test_utf8_cyrillic_spans);
    RUN_TEST(test_ast_span_merging_and_typeref);
    RUN_TEST(test_russian_syntax_diagnostic_format);
    RUN_TEST(test_multi_error_recovery);
    RUN_TEST(test_typo_suggestions);
    RUN_TEST(test_ansi_color_output);
    RUN_TEST(test_lexer_diagnostics);
    RUN_TEST(test_imported_module_source_manager);

    std::cout << "============================================================" << std::endl;
    std::cout << " Result: " << g_passed << " / " << g_total << " tests passed." << std::endl;
    std::cout << "============================================================" << std::endl;
    return (g_passed == g_total) ? 0 : 1;
}
