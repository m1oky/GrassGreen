#ifndef GRASS_DIAGNOSTIC_H
#define GRASS_DIAGNOSTIC_H

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <ostream>
#include <string>
#include <unordered_map>
#include <vector>

// ============================================================================
// SourceSpan — compact UTF-8-aware source coordinate range
// ============================================================================
struct SourceSpan {
    uint32_t file_id = 0;     // 0 = unset/unknown, >= 1 = index in SourceManager
    uint32_t line = 1;        // 1-based start line
    uint32_t end_line = 1;    // 1-based end line
    uint32_t col_start = 1;   // 1-based UTF-8 character column on start line
    uint32_t col_end = 1;     // 1-based UTF-8 character column on end_line (exclusive)
    uint32_t byte_offset = 0; // 0-based byte offset in source buffer
    uint32_t byte_len = 0;    // length in bytes

    SourceSpan() = default;
    SourceSpan(uint32_t fid, uint32_t l, uint32_t cs, uint32_t ce,
               uint32_t boff = 0, uint32_t blen = 0, uint32_t el = 0)
        : file_id(fid),
          line(l),
          end_line(el == 0 ? l : el),
          col_start(cs),
          col_end(ce),
          byte_offset(boff),
          byte_len(blen) {}

    bool isValid() const { return line > 0 && col_start > 0; }

    uint32_t widthCols() const {
        if (end_line != line) return 1;
        return (col_end > col_start) ? (col_end - col_start) : 1;
    }

    static SourceSpan merge(const SourceSpan& start, const SourceSpan& end) {
        if (!start.isValid()) return end;
        if (!end.isValid()) return start;
        if (start.file_id != 0 && end.file_id != 0 && start.file_id != end.file_id) {
            return start;
        }
        uint32_t fid = (start.file_id != 0) ? start.file_id : end.file_id;
        bool start_first = (start.line < end.line) ||
                           (start.line == end.line && start.col_start <= end.col_start);
        const SourceSpan& a = start_first ? start : end;
        const SourceSpan& b = start_first ? end : start;

        uint32_t res_end_line = std::max(a.end_line, b.end_line);
        uint32_t res_col_end = b.col_end;
        if (a.end_line == b.end_line) {
            res_col_end = std::max(a.col_end, b.col_end);
        } else if (a.end_line > b.end_line) {
            res_col_end = a.col_end;
        }

        uint32_t b_start = std::min(a.byte_offset, b.byte_offset);
        uint32_t b_end = std::max(a.byte_offset + a.byte_len, b.byte_offset + b.byte_len);
        uint32_t blen = (b_end >= b_start) ? (b_end - b_start) : 0;

        return SourceSpan(fid, a.line, a.col_start, res_col_end, b_start, blen, res_end_line);
    }

    // Create a zero-width point span positioned immediately after this span
    SourceSpan after() const {
        uint32_t l = (end_line >= line) ? end_line : line;
        uint32_t c = (col_end >= col_start) ? col_end : col_start;
        return SourceSpan(file_id, l, c, c + 1, byte_offset + byte_len, 0, l);
    }

    std::string fileName() const;
};

// ============================================================================
// SourceLocation — compatibility wrapper carrying resolved file + span
// ============================================================================
struct SourceLocation {
    std::string file;
    int line = 1;
    int col = 1;
    SourceSpan span;

    SourceLocation() = default;
    SourceLocation(const std::string& f, int l, int c)
        : file(f),
          line(l),
          col(c),
          span(0,
               static_cast<uint32_t>(l > 0 ? l : 1),
               static_cast<uint32_t>(c > 0 ? c : 1),
               static_cast<uint32_t>(c > 0 ? c : 1)) {}
    SourceLocation(int l, int c)
        : file(""),
          line(l),
          col(c),
          span(0,
               static_cast<uint32_t>(l > 0 ? l : 1),
               static_cast<uint32_t>(c > 0 ? c : 1),
               static_cast<uint32_t>(c > 0 ? c : 1)) {}
    SourceLocation(const SourceSpan& s, const std::string& fallback_file = "");

    std::string toString() const {
        if (file.empty()) return std::to_string(line) + ":" + std::to_string(col);
        return file + ":" + std::to_string(line) + ":" + std::to_string(col);
    }
};

// ============================================================================
// SourceManager — stores loaded source buffers & O(1) line lookup tables
// ============================================================================
class SourceManager {
public:
    struct SourceFile {
        uint32_t id = 0; // 1-based
        std::string filename;
        std::string content;
        std::vector<uint32_t> line_offsets;
        bool has_content = false;
    };

    static SourceManager& global();

    // Add or update a source buffer for a filename and return its 1-based file_id.
    uint32_t addFile(const std::string& filename, const std::string& content);

    // Register a filename without content (if not already registered).
    uint32_t registerFile(const std::string& filename);

    // Lookup file_id by filename (0 if not registered).
    uint32_t findFileId(const std::string& filename) const;

    // Get display filename for file_id (empty string if invalid).
    const std::string& getFilename(uint32_t file_id) const;

    // Get full SourceFile entry (nullptr if invalid).
    const SourceFile* getFile(uint32_t file_id) const;

    // Instantly fetch a 1-based source line (without trailing \r/\n).
    std::string getLine(uint32_t file_id, uint32_t line_num) const;

    // Convenience overload using filename.
    std::string getLine(const std::string& filename, uint32_t line_num) const;

    uint32_t getLineCount(uint32_t file_id) const;

    void clear();

private:
    std::vector<SourceFile> files_; // index = file_id - 1
    std::unordered_map<std::string, uint32_t> path_to_id_;

    static std::string normalizeKey(const std::string& path);
    static void buildLineOffsets(SourceFile& sf);
};

// ============================================================================
// Diagnostics & DiagnosticEngine
// ============================================================================
enum class DiagnosticSeverity {
    Error,
    Warning,
    Note
};

enum class DiagnosticStage {
    Lexer,
    Syntax,
    Semantic,
    Import,
    Compiler
};

struct Diagnostic {
    DiagnosticSeverity severity = DiagnosticSeverity::Error;
    DiagnosticStage stage = DiagnosticStage::Syntax;
    std::string code;
    SourceSpan span;
    SourceLocation loc;
    std::string message;
    std::string hint;

    Diagnostic() = default;

    Diagnostic(DiagnosticSeverity sev, const SourceLocation& l, const std::string& msg,
               const std::string& h = "", DiagnosticStage st = DiagnosticStage::Syntax,
               const std::string& c = "")
        : severity(sev), stage(st), code(c), span(l.span), loc(l), message(msg), hint(h) {
        if (!span.isValid() && l.line > 0) {
            span.line = static_cast<uint32_t>(l.line);
            span.end_line = span.line;
            span.col_start = static_cast<uint32_t>(l.col > 0 ? l.col : 1);
            span.col_end = span.col_start;
        }
    }

    Diagnostic(DiagnosticSeverity sev, DiagnosticStage st, const std::string& c,
               const SourceSpan& s, const std::string& msg, const std::string& h = "",
               const SourceManager* sm = nullptr)
        : severity(sev), stage(st), code(c), span(s), message(msg), hint(h) {
        std::string fname;
        if (sm && s.file_id != 0) fname = sm->getFilename(s.file_id);
        else if (s.file_id != 0) fname = SourceManager::global().getFilename(s.file_id);
        loc = SourceLocation(s, fname);
    }

    std::string format() const {
        std::string s = "[";
        if (severity == DiagnosticSeverity::Error) s += "Error";
        else if (severity == DiagnosticSeverity::Warning) s += "Warning";
        else s += "Note";
        if (!code.empty()) s += " " + code;
        s += "] " + loc.toString() + ": " + message;
        if (!hint.empty()) {
            s += " (hint: " + hint + ")";
        }
        return s;
    }
};

class DiagnosticEngine {
public:
    enum class ColorMode {
        Auto,
        Always,
        Never
    };

    explicit DiagnosticEngine(SourceManager* sm = nullptr, bool lang_ru = false, ColorMode color = ColorMode::Auto)
        : sm_(sm ? sm : &SourceManager::global()), lang_ru_(lang_ru), color_mode_(color) {}

    void setSourceManager(SourceManager* sm) { sm_ = sm ? sm : &SourceManager::global(); }
    SourceManager* sourceManager() const { return sm_; }

    void setLangRu(bool ru) { lang_ru_ = ru; }
    bool isLangRu() const { return lang_ru_; }

    void setColorMode(ColorMode mode) { color_mode_ = mode; }
    ColorMode colorMode() const { return color_mode_; }

    void setMaxErrors(size_t max_err) { max_errors_ = max_err; }
    size_t maxErrors() const { return max_errors_; }

    void report(const Diagnostic& diag);

    void report(DiagnosticSeverity sev, DiagnosticStage stage, const std::string& code,
                const SourceSpan& span, const std::string& msg, const std::string& hint = "");

    void reportError(DiagnosticStage stage, const std::string& code, const SourceSpan& span,
                     const std::string& msg, const std::string& hint = "");

    void reportWarning(DiagnosticStage stage, const std::string& code, const SourceSpan& span,
                       const std::string& msg, const std::string& hint = "");

    void reportNote(DiagnosticStage stage, const std::string& code, const SourceSpan& span,
                    const std::string& msg, const std::string& hint = "");

    const std::vector<Diagnostic>& diagnostics() const { return diagnostics_; }
    bool hasErrors() const;
    size_t errorCount() const;
    size_t warningCount() const;
    void clear();

    std::string formatDiagnostic(const Diagnostic& d, bool use_color) const;
    std::string formatAll(bool use_color = false, bool include_summary = true) const;
    void printAll(std::ostream& os = std::cerr, bool include_summary = true) const;

    static bool isTerminalTTY(FILE* stream = stderr);
    bool shouldUseColor(FILE* stream = stderr) const;

    // Fuzzy matching for typo suggestions ("Did you mean ...?")
    static size_t levenshteinDistance(const std::string& a, const std::string& b);
    static std::string findClosestMatch(const std::string& target,
                                        const std::vector<std::string>& candidates);
    static std::string makeTypoHint(const std::string& target,
                                    const std::vector<std::string>& candidates,
                                    bool lang_ru);

    // UTF-8 utilities
    static uint32_t countUtf8Codepoints(const std::string& s, size_t start = 0, size_t end = std::string::npos);

private:
    SourceManager* sm_;
    bool lang_ru_ = false;
    ColorMode color_mode_ = ColorMode::Auto;
    size_t max_errors_ = 100;
    std::vector<Diagnostic> diagnostics_;
    bool limit_reached_notified_ = false;

    std::string stageTitle(DiagnosticSeverity sev, DiagnosticStage stage) const;
};

#endif // GRASS_DIAGNOSTIC_H
