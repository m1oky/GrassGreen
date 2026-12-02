#include "frontend/GrassDiagnostic.h"

#include <cctype>
#include <cstdlib>
#include <sstream>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif

// ============================================================================
// SourceSpan & SourceLocation
// ============================================================================
std::string SourceSpan::fileName() const {
    if (file_id == 0) return "";
    return SourceManager::global().getFilename(file_id);
}

SourceLocation::SourceLocation(const SourceSpan& s, const std::string& fallback_file)
    : file(!fallback_file.empty() ? fallback_file : s.fileName()),
      line(static_cast<int>(s.line > 0 ? s.line : 1)),
      col(static_cast<int>(s.col_start > 0 ? s.col_start : 1)),
      span(s) {}

// ============================================================================
// SourceManager
// ============================================================================
SourceManager& SourceManager::global() {
    static SourceManager instance;
    return instance;
}

std::string SourceManager::normalizeKey(const std::string& path) {
    std::string k = path;
    for (char& c : k) {
        if (c == '\\') c = '/';
#if defined(_WIN32)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
#endif
    }
    return k;
}

void SourceManager::buildLineOffsets(SourceFile& sf) {
    sf.line_offsets.clear();
    sf.line_offsets.push_back(0);
    const std::string& s = sf.content;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\n') {
            sf.line_offsets.push_back(static_cast<uint32_t>(i + 1));
        }
    }
}

uint32_t SourceManager::addFile(const std::string& filename, const std::string& content) {
    if (filename.empty()) {
        SourceFile sf;
        sf.id = static_cast<uint32_t>(files_.size() + 1);
        sf.filename = "<memory>";
        sf.content = content;
        sf.has_content = true;
        buildLineOffsets(sf);
        files_.push_back(std::move(sf));
        return files_.back().id;
    }

    std::string key = normalizeKey(filename);
    auto it = path_to_id_.find(key);
    if (it != path_to_id_.end()) {
        uint32_t id = it->second;
        SourceFile& sf = files_[id - 1];
        sf.filename = filename;
        sf.content = content;
        sf.has_content = true;
        buildLineOffsets(sf);
        return id;
    }

    SourceFile sf;
    sf.id = static_cast<uint32_t>(files_.size() + 1);
    sf.filename = filename;
    sf.content = content;
    sf.has_content = true;
    buildLineOffsets(sf);
    files_.push_back(std::move(sf));
    path_to_id_[key] = files_.back().id;
    return files_.back().id;
}

uint32_t SourceManager::registerFile(const std::string& filename) {
    if (filename.empty()) return 0;
    std::string key = normalizeKey(filename);
    auto it = path_to_id_.find(key);
    if (it != path_to_id_.end()) {
        return it->second;
    }
    SourceFile sf;
    sf.id = static_cast<uint32_t>(files_.size() + 1);
    sf.filename = filename;
    sf.has_content = false;
    files_.push_back(std::move(sf));
    path_to_id_[key] = files_.back().id;
    return files_.back().id;
}

uint32_t SourceManager::findFileId(const std::string& filename) const {
    if (filename.empty()) return 0;
    auto it = path_to_id_.find(normalizeKey(filename));
    return (it != path_to_id_.end()) ? it->second : 0;
}

const std::string& SourceManager::getFilename(uint32_t file_id) const {
    static const std::string kEmpty;
    if (file_id == 0 || file_id > files_.size()) return kEmpty;
    return files_[file_id - 1].filename;
}

const SourceManager::SourceFile* SourceManager::getFile(uint32_t file_id) const {
    if (file_id == 0 || file_id > files_.size()) return nullptr;
    return &files_[file_id - 1];
}

std::string SourceManager::getLine(uint32_t file_id, uint32_t line_num) const {
    const SourceFile* sf = getFile(file_id);
    if (!sf || !sf->has_content || line_num == 0 || line_num > sf->line_offsets.size()) {
        return "";
    }
    uint32_t start = sf->line_offsets[line_num - 1];
    uint32_t end = (line_num < sf->line_offsets.size())
                       ? (sf->line_offsets[line_num] - 1)
                       : static_cast<uint32_t>(sf->content.size());

    // Strip UTF-8 BOM on line 1 so visual columns match lexer columns
    if (line_num == 1 && end >= start + 3 &&
        static_cast<unsigned char>(sf->content[start]) == 0xEF &&
        static_cast<unsigned char>(sf->content[start + 1]) == 0xBB &&
        static_cast<unsigned char>(sf->content[start + 2]) == 0xBF) {
        start += 3;
    }
    if (end > start && sf->content[end - 1] == '\r') {
        end--;
    }
    if (end <= start) return "";
    return sf->content.substr(start, end - start);
}

std::string SourceManager::getLine(const std::string& filename, uint32_t line_num) const {
    uint32_t fid = findFileId(filename);
    if (fid == 0) return "";
    return getLine(fid, line_num);
}

uint32_t SourceManager::getLineCount(uint32_t file_id) const {
    const SourceFile* sf = getFile(file_id);
    if (!sf || !sf->has_content) return 0;
    return static_cast<uint32_t>(sf->line_offsets.size());
}

void SourceManager::clear() {
    files_.clear();
    path_to_id_.clear();
}

// ============================================================================
// DiagnosticEngine
// ============================================================================
void DiagnosticEngine::report(const Diagnostic& diag) {
    if (diag.severity == DiagnosticSeverity::Error) {
        size_t err_cnt = errorCount();
        if (err_cnt >= max_errors_) {
            if (!limit_reached_notified_) {
                limit_reached_notified_ = true;
                Diagnostic limit_d;
                limit_d.severity = DiagnosticSeverity::Note;
                limit_d.stage = DiagnosticStage::Compiler;
                limit_d.span = diag.span;
                limit_d.loc = diag.loc;
                limit_d.message = lang_ru_
                    ? "Достигнут лимит отображаемых ошибок; остальные ошибки скрыты"
                    : "Too many errors emitted; remaining errors suppressed";
                diagnostics_.push_back(std::move(limit_d));
            }
            return;
        }
    }
    Diagnostic copy = diag;
    if (copy.loc.file.empty() && copy.span.file_id != 0 && sm_) {
        copy.loc = SourceLocation(copy.span, sm_->getFilename(copy.span.file_id));
    }
    diagnostics_.push_back(std::move(copy));
}

void DiagnosticEngine::report(DiagnosticSeverity sev, DiagnosticStage stage, const std::string& code,
                              const SourceSpan& span, const std::string& msg, const std::string& hint) {
    report(Diagnostic(sev, stage, code, span, msg, hint, sm_));
}

void DiagnosticEngine::reportError(DiagnosticStage stage, const std::string& code, const SourceSpan& span,
                                   const std::string& msg, const std::string& hint) {
    report(DiagnosticSeverity::Error, stage, code, span, msg, hint);
}

void DiagnosticEngine::reportWarning(DiagnosticStage stage, const std::string& code, const SourceSpan& span,
                                     const std::string& msg, const std::string& hint) {
    report(DiagnosticSeverity::Warning, stage, code, span, msg, hint);
}

void DiagnosticEngine::reportNote(DiagnosticStage stage, const std::string& code, const SourceSpan& span,
                                  const std::string& msg, const std::string& hint) {
    report(DiagnosticSeverity::Note, stage, code, span, msg, hint);
}

bool DiagnosticEngine::hasErrors() const {
    for (const auto& d : diagnostics_) {
        if (d.severity == DiagnosticSeverity::Error) return true;
    }
    return false;
}

size_t DiagnosticEngine::errorCount() const {
    size_t c = 0;
    for (const auto& d : diagnostics_) {
        if (d.severity == DiagnosticSeverity::Error) c++;
    }
    return c;
}

size_t DiagnosticEngine::warningCount() const {
    size_t c = 0;
    for (const auto& d : diagnostics_) {
        if (d.severity == DiagnosticSeverity::Warning) c++;
    }
    return c;
}

void DiagnosticEngine::clear() {
    diagnostics_.clear();
    limit_reached_notified_ = false;
}

bool DiagnosticEngine::isTerminalTTY(FILE* stream) {
    if (!stream) return false;
    const char* no_color = std::getenv("NO_COLOR");
    if (no_color && no_color[0] != '\0') return false;

    const char* force_color = std::getenv("FORCE_COLOR");
    if (force_color && force_color[0] != '\0' && force_color[0] != '0') return true;

#if defined(_WIN32)
    int fd = _fileno(stream);
    if (fd < 0 || !_isatty(fd)) return false;
    HANDLE h = reinterpret_cast<HANDLE>(_get_osfhandle(fd));
    if (h != INVALID_HANDLE_VALUE) {
        DWORD mode = 0;
        if (GetConsoleMode(h, &mode)) {
            if (!(mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING)) {
                SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
            }
            return true;
        }
    }
    return false;
#else
    int fd = fileno(stream);
    if (fd < 0 || !isatty(fd)) return false;
    const char* term = std::getenv("TERM");
    if (term && std::string(term) == "dumb") return false;
    return true;
#endif
}

bool DiagnosticEngine::shouldUseColor(FILE* stream) const {
    if (color_mode_ == ColorMode::Always) return true;
    if (color_mode_ == ColorMode::Never) return false;
    return isTerminalTTY(stream);
}

uint32_t DiagnosticEngine::countUtf8Codepoints(const std::string& s, size_t start, size_t end) {
    if (end == std::string::npos || end > s.size()) end = s.size();
    uint32_t cnt = 0;
    for (size_t i = start; i < end; ++i) {
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) {
            cnt++;
        }
    }
    return cnt;
}

std::string DiagnosticEngine::stageTitle(DiagnosticSeverity sev, DiagnosticStage stage) const {
    if (sev == DiagnosticSeverity::Warning) {
        return lang_ru_ ? "Предупреждение" : "Warning";
    }
    if (sev == DiagnosticSeverity::Note) {
        return lang_ru_ ? "Примечание" : "Note";
    }
    switch (stage) {
        case DiagnosticStage::Lexer:    return lang_ru_ ? "Ошибка лексера" : "Lexical error";
        case DiagnosticStage::Syntax:   return lang_ru_ ? "Ошибка синтаксиса" : "Syntax error";
        case DiagnosticStage::Semantic: return lang_ru_ ? "Ошибка семантики" : "Semantic error";
        case DiagnosticStage::Import:   return lang_ru_ ? "Ошибка импорта" : "Import error";
        case DiagnosticStage::Compiler: return lang_ru_ ? "Ошибка компилятора" : "Compiler error";
    }
    return lang_ru_ ? "Ошибка" : "Error";
}

namespace {

// Expand '\t' to 4 spaces while mapping 1-based UTF-8 character columns to display columns.
struct ExpandedLine {
    std::string display_text;
    std::vector<uint32_t> col_to_display_offset; // index = (col - 1), size = num_codepoints + 1
};

ExpandedLine expandLineTabs(const std::string& raw_line) {
    ExpandedLine res;
    res.col_to_display_offset.push_back(0);
    uint32_t visual_col = 0;
    for (size_t i = 0; i < raw_line.size();) {
        unsigned char c = static_cast<unsigned char>(raw_line[i]);
        size_t char_len = 1;
        if ((c & 0x80) != 0) {
            while (i + char_len < raw_line.size() &&
                   (static_cast<unsigned char>(raw_line[i + char_len]) & 0xC0) == 0x80) {
                char_len++;
            }
        }
        if (c == '\t') {
            res.display_text.append("    ");
            visual_col += 4;
        } else {
            res.display_text.append(raw_line, i, char_len);
            visual_col += 1;
        }
        res.col_to_display_offset.push_back(visual_col);
        i += char_len;
    }
    return res;
}

std::string padLeft(uint32_t num, size_t width) {
    std::string s = std::to_string(num);
    if (s.size() < width) return std::string(width - s.size(), ' ') + s;
    return s;
}

} // namespace

std::string DiagnosticEngine::formatDiagnostic(const Diagnostic& d, bool use_color) const {
    const char* c_reset   = use_color ? "\x1b[0m" : "";
    const char* c_bold    = use_color ? "\x1b[1m" : "";
    const char* c_gutter  = use_color ? "\x1b[36m" : "";
    const char* c_hint    = use_color ? "\x1b[1;32m" : "";
    const char* c_sev     = "";
    if (use_color) {
        if (d.severity == DiagnosticSeverity::Error) c_sev = "\x1b[1;31m";
        else if (d.severity == DiagnosticSeverity::Warning) c_sev = "\x1b[1;33m";
        else c_sev = "\x1b[1;36m";
    }

    uint32_t file_id = d.span.file_id;
    std::string fname = d.loc.file;
    if (file_id == 0 && !fname.empty() && sm_) {
        file_id = sm_->findFileId(fname);
    }
    if (fname.empty() && file_id != 0 && sm_) {
        fname = sm_->getFilename(file_id);
    }

    uint32_t err_line = d.span.isValid() ? d.span.line : static_cast<uint32_t>(std::max(1, d.loc.line));
    uint32_t err_col  = d.span.isValid() ? d.span.col_start : static_cast<uint32_t>(std::max(1, d.loc.col));

    std::ostringstream out;

    // Header: "Ошибка синтаксиса [E104] в файле main.grass:12:18"
    out << c_sev << stageTitle(d.severity, d.stage);
    if (!d.code.empty()) {
        out << " [" << d.code << "]";
    }
    out << c_reset;
    if (!fname.empty()) {
        out << (lang_ru_ ? " в файле " : " in file ")
            << c_bold << fname << ":" << err_line << ":" << err_col << c_reset;
    } else if (err_line > 0) {
        out << " " << c_bold << err_line << ":" << err_col << c_reset;
    }

    const SourceManager::SourceFile* sf = (sm_ && file_id != 0) ? sm_->getFile(file_id) : nullptr;
    bool has_snippet = (sf && sf->has_content && err_line >= 1 && err_line <= sf->line_offsets.size());

    if (!has_snippet) {
        out << ": " << d.message << "\n";
        if (!d.hint.empty()) {
            out << "  " << c_hint << (lang_ru_ ? "подсказка: " : "hint: ") << c_reset << d.hint << "\n";
        }
        return out.str();
    }

    out << "\n";

    uint32_t total_lines = static_cast<uint32_t>(sf->line_offsets.size());
    uint32_t max_shown_line = (err_line < total_lines) ? (err_line + 1) : err_line;
    size_t gutter_w = std::max<size_t>(5, std::to_string(max_shown_line).size() + 1);
    std::string empty_gutter(gutter_w, ' ');

    // Previous context line (line - 1)
    if (err_line > 1) {
        ExpandedLine prev_exp = expandLineTabs(sm_->getLine(file_id, err_line - 1));
        out << c_gutter << padLeft(err_line - 1, gutter_w) << " | " << c_reset
            << prev_exp.display_text << "\n";
    }

    // Target line
    ExpandedLine cur_exp = expandLineTabs(sm_->getLine(file_id, err_line));
    out << c_gutter << padLeft(err_line, gutter_w) << " | " << c_reset
        << cur_exp.display_text << "\n";

    // Underline with carets (^^^) + message
    uint32_t max_cp = static_cast<uint32_t>(cur_exp.col_to_display_offset.size() - 1);
    uint32_t start_cp_idx = (err_col > 0) ? (err_col - 1) : 0;
    if (start_cp_idx > max_cp) start_cp_idx = max_cp;

    uint32_t end_cp_idx = start_cp_idx + 1;
    if (d.span.isValid()) {
        if (d.span.end_line > d.span.line) {
            end_cp_idx = std::max(start_cp_idx + 1, max_cp);
        } else if (d.span.col_end > d.span.col_start) {
            end_cp_idx = start_cp_idx + (d.span.col_end - d.span.col_start);
        }
    }
    if (end_cp_idx > max_cp && start_cp_idx < max_cp) {
        end_cp_idx = max_cp;
    }

    uint32_t vis_start = cur_exp.col_to_display_offset[start_cp_idx];
    uint32_t vis_end = (end_cp_idx <= max_cp)
                           ? cur_exp.col_to_display_offset[end_cp_idx]
                           : (vis_start + (end_cp_idx - start_cp_idx));
    uint32_t caret_count = (vis_end > vis_start) ? (vis_end - vis_start) : 1;

    out << c_gutter << empty_gutter << " | " << c_reset
        << std::string(vis_start, ' ')
        << c_sev << std::string(caret_count, '^') << " " << d.message << c_reset << "\n";

    // Next context line (line + 1)
    if (err_line < total_lines) {
        ExpandedLine next_exp = expandLineTabs(sm_->getLine(file_id, err_line + 1));
        out << c_gutter << padLeft(err_line + 1, gutter_w) << " | " << c_reset
            << next_exp.display_text << "\n";
    }

    // Hint line (e.g. typo suggestion or actionable fix)
    if (!d.hint.empty()) {
        out << c_gutter << empty_gutter << " = " << c_reset
            << c_hint << (lang_ru_ ? "подсказка: " : "hint: ") << c_reset << d.hint << "\n";
    }

    return out.str();
}

std::string DiagnosticEngine::formatAll(bool use_color, bool include_summary) const {
    std::ostringstream out;
    for (size_t i = 0; i < diagnostics_.size(); ++i) {
        if (i > 0) out << "\n";
        out << formatDiagnostic(diagnostics_[i], use_color);
    }
    if (include_summary && !diagnostics_.empty()) {
        size_t errs = errorCount();
        size_t warns = warningCount();
        const char* c_reset = use_color ? "\x1b[0m" : "";
        const char* c_bold  = use_color ? "\x1b[1m" : "";
        const char* c_err   = (use_color && errs > 0) ? "\x1b[1;31m" : c_bold;
        out << "\n" << c_err;
        if (lang_ru_) {
            out << "Итого: ошибок — " << errs;
            if (warns > 0) out << ", предупреждений — " << warns;
            out << ".";
        } else {
            out << "Summary: " << errs << " error(s)";
            if (warns > 0) out << ", " << warns << " warning(s)";
            out << ".";
        }
        out << c_reset << "\n";
    }
    return out.str();
}

void DiagnosticEngine::printAll(std::ostream& os, bool include_summary) const {
    FILE* stream = (&os == &std::cout) ? stdout : stderr;
    bool use_color = shouldUseColor(stream);
    os << formatAll(use_color, include_summary);
    os.flush();
}

// ============================================================================
// Fuzzy Matching (Levenshtein Distance) for Typo Suggestions
// ============================================================================
size_t DiagnosticEngine::levenshteinDistance(const std::string& a, const std::string& b) {
    const size_t n = a.size();
    const size_t m = b.size();
    if (n == 0) return m;
    if (m == 0) return n;

    std::vector<size_t> prev(m + 1), curr(m + 1);
    for (size_t j = 0; j <= m; ++j) prev[j] = j;

    for (size_t i = 1; i <= n; ++i) {
        curr[0] = i;
        unsigned char ca = static_cast<unsigned char>(a[i - 1]);
        unsigned char la = static_cast<unsigned char>(std::tolower(ca));
        for (size_t j = 1; j <= m; ++j) {
            unsigned char cb = static_cast<unsigned char>(b[j - 1]);
            unsigned char lb = static_cast<unsigned char>(std::tolower(cb));
            size_t cost = (la == lb) ? 0 : 1;
            curr[j] = std::min({
                prev[j] + 1,
                curr[j - 1] + 1,
                prev[j - 1] + cost
            });
        }
        prev.swap(curr);
    }
    return prev[m];
}

std::string DiagnosticEngine::findClosestMatch(const std::string& target,
                                               const std::vector<std::string>& candidates) {
    if (target.empty() || candidates.empty()) return "";

    size_t max_dist = (target.size() <= 3) ? 1 : (target.size() <= 6 ? 2 : 3);
    bool target_has_mangle = (target.find("__") != std::string::npos);

    std::string best;
    size_t best_dist = max_dist + 1;
    bool best_exact_case_prefix = false;

    for (const auto& cand : candidates) {
        if (cand.empty() || cand == target) continue;
        if (!target_has_mangle && cand.find("__") != std::string::npos) continue;
        if (cand.size() > target.size() + max_dist || target.size() > cand.size() + max_dist) {
            continue;
        }
        size_t d = levenshteinDistance(target, cand);
        if (d <= max_dist) {
            bool prefix_match = (cand[0] == target[0]);
            if (d < best_dist || (d == best_dist && prefix_match && !best_exact_case_prefix)) {
                best_dist = d;
                best = cand;
                best_exact_case_prefix = prefix_match;
            }
        }
    }
    return best;
}

std::string DiagnosticEngine::makeTypoHint(const std::string& target,
                                           const std::vector<std::string>& candidates,
                                           bool lang_ru) {
    std::string match = findClosestMatch(target, candidates);
    if (match.empty()) return "";
    if (lang_ru) {
        return "Возможно, вы имели в виду '" + match + "'?";
    }
    return "Did you mean '" + match + "'?";
}
