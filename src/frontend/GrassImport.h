// =============================================================================
//  GrassGreen 4.0 — Module Import & Dependency Resolver (Import Pass)
//  Файл создан Архитектором. Реализация — Кодер Синтаксиса и Кодер Ядра.
// =============================================================================
#ifndef GRASS_IMPORT_H
#define GRASS_IMPORT_H

#include <vector>
#include <string>
#include <unordered_set>
#include "frontend/GrassSyntax.h"

namespace GrassImport {

    struct ImportError {
        std::string file;
        int line = 1;
        int col = 1;
        std::string message;
    };

    struct ImportStats {
        size_t total_modules_imported = 0;
        size_t total_tokens_after_import = 0;
        bool has_error = false;
        bool quiet = false;
        std::string replaced_source_filepath;
        std::vector<ImportError> errors;
    };

    // Главная функция рекурсивного разрешения директив import / include
    std::vector<GrassToken> resolveImports(
        const std::vector<GrassToken>& root_tokens,
        const std::string& root_filepath,
        ImportStats* out_stats = nullptr,
        SourceManager* sm = nullptr,
        DiagnosticEngine* diag = nullptr,
        bool lang_ru = false
    );

    // Разрешение импортов проекта с автоподключением всех модулей (--all)
    std::vector<GrassToken> resolveProjectImports(
        const std::vector<GrassToken>& entry_tokens,
        const std::string& entry_filepath,
        const std::vector<std::string>& extra_module_files,
        ImportStats* out_stats = nullptr
    );

} // namespace GrassImport

#endif // GRASS_IMPORT_H
