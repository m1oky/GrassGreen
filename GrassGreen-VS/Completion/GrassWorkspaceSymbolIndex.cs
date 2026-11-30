using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using GrassGreen.VisualStudio.Constants;
using GrassGreen.VisualStudio.Parser;

namespace GrassGreen.VisualStudio.Completion
{
    internal sealed class WorkspaceIndexResult
    {
        public List<GrassSymbol> Symbols { get; } = new List<GrassSymbol>();
        public Dictionary<string, GrassSymbol> Structs { get; } = new Dictionary<string, GrassSymbol>(StringComparer.Ordinal);
        public Dictionary<string, GrassSymbol> Enums { get; } = new Dictionary<string, GrassSymbol>(StringComparer.Ordinal);
        public List<string> DiscoveredDirectives { get; } = new List<string>();
    }

    internal static class GrassWorkspaceSymbolIndex
    {
        private sealed class CachedFileParse
        {
            public DateTime LastWriteUtc { get; set; }
            public GrassParseResult ParseResult { get; set; }
        }

        private static readonly ConcurrentDictionary<string, CachedFileParse> FileCache =
            new ConcurrentDictionary<string, CachedFileParse>(StringComparer.OrdinalIgnoreCase);

        public static WorkspaceIndexResult Collect(string currentFilePath)
        {
            var result = new WorkspaceIndexResult();
            var visitedPaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var seenDirectives = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

            string currentNorm = NormalizePath(currentFilePath);

            // 1. Project directory (*.grass and src/*.grass)
            if (!string.IsNullOrEmpty(currentFilePath))
            {
                try
                {
                    string projectDir = Path.GetDirectoryName(currentFilePath);
                    if (!string.IsNullOrEmpty(projectDir) && Directory.Exists(projectDir))
                    {
                        ScanDirectory(projectDir, currentNorm, visitedPaths, seenDirectives, result);
                        string srcDir = Path.Combine(projectDir, "src");
                        if (Directory.Exists(srcDir))
                        {
                            ScanDirectory(srcDir, currentNorm, visitedPaths, seenDirectives, result);
                        }
                    }
                }
                catch
                {
                }
            }

            // 2. Standard library directory (C:\GrassGreen\stdlib\*.grass)
            try
            {
                if (Directory.Exists(GrassLanguageData.DefaultStdlibDir))
                {
                    ScanDirectory(GrassLanguageData.DefaultStdlibDir, currentNorm, visitedPaths, seenDirectives, result);
                }
            }
            catch
            {
            }

            return result;
        }

        private static void ScanDirectory(
            string directory,
            string currentNorm,
            HashSet<string> visitedPaths,
            HashSet<string> seenDirectives,
            WorkspaceIndexResult result)
        {
            IEnumerable<string> files;
            try
            {
                files = Directory.EnumerateFiles(directory, "*.grass", SearchOption.TopDirectoryOnly);
            }
            catch
            {
                return;
            }

            foreach (string file in files)
            {
                string fileName = Path.GetFileName(file);
                if (string.IsNullOrEmpty(fileName) || fileName.IndexOf("_grg_check_", StringComparison.OrdinalIgnoreCase) >= 0)
                    continue;

                string directiveName = "!" + Path.GetFileNameWithoutExtension(file) + "!";
                if (seenDirectives.Add(directiveName))
                {
                    result.DiscoveredDirectives.Add(directiveName);
                }

                string norm = NormalizePath(file);
                if (!string.IsNullOrEmpty(currentNorm) && string.Equals(norm, currentNorm, StringComparison.OrdinalIgnoreCase))
                    continue;
                if (!visitedPaths.Add(norm))
                    continue;

                GrassParseResult parsed = GetOrParseFile(file);
                if (parsed == null) continue;

                foreach (var sym in parsed.Symbols)
                {
                    if (sym.Kind == GrassSymbolKind.Function && sym.ScopeName == "global")
                    {
                        result.Symbols.Add(sym);
                    }
                    else if (sym.Kind == GrassSymbolKind.Variable && sym.ScopeName == "global")
                    {
                        result.Symbols.Add(sym);
                    }
                    else if (sym.Kind == GrassSymbolKind.Struct)
                    {
                        result.Symbols.Add(sym);
                        if (!result.Structs.ContainsKey(sym.Name))
                            result.Structs[sym.Name] = sym;
                    }
                    else if (sym.Kind == GrassSymbolKind.Enum)
                    {
                        result.Symbols.Add(sym);
                        if (!result.Enums.ContainsKey(sym.Name))
                            result.Enums[sym.Name] = sym;
                    }
                }
            }
        }

        private static GrassParseResult GetOrParseFile(string filePath)
        {
            try
            {
                DateTime mtime = File.GetLastWriteTimeUtc(filePath);
                if (FileCache.TryGetValue(filePath, out var cached) && cached.LastWriteUtc == mtime)
                    return cached.ParseResult;

                string text = File.ReadAllText(filePath);
                var lexer = new GrassLexer(text);
                var tokens = lexer.Tokenize();
                var parser = new GrassParser(tokens, filePath);
                GrassParseResult parsed = parser.Parse();

                FileCache[filePath] = new CachedFileParse
                {
                    LastWriteUtc = mtime,
                    ParseResult = parsed
                };
                return parsed;
            }
            catch
            {
                return null;
            }
        }

        private static string NormalizePath(string path)
        {
            if (string.IsNullOrEmpty(path)) return string.Empty;
            try { return Path.GetFullPath(path); } catch { return path; }
        }
    }
}
