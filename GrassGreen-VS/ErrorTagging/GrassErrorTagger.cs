using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.VisualStudio.Shell;
using Microsoft.VisualStudio.Text;
using Microsoft.VisualStudio.Text.Adornments;
using Microsoft.VisualStudio.Text.Tagging;
using GrassGreen.VisualStudio.Execution;
using GrassGreen.VisualStudio.Parser;

namespace GrassGreen.VisualStudio.ErrorTagging
{
    public class GrassErrorTagger : ITagger<IErrorTag>, IDisposable
    {
        private static readonly Regex CheckOutputRegex = new Regex(
            @"^(.+?):(\d+):(\d+):\s*(error|warning|note):\s*(.+)$",
            RegexOptions.Compiled | RegexOptions.IgnoreCase);

        private readonly ITextBuffer _buffer;
        private readonly ITextDocumentFactoryService _documentFactory;
        private readonly object _stateLock = new object();

        private GrassParseResult _latestParseResult;
        private List<GrassSyntaxError> _latestDiagnostics = new List<GrassSyntaxError>();
        private CancellationTokenSource _debounceCts;
        private Process _activeCheckProcess;
        private bool _disposed;

        public event EventHandler<SnapshotSpanEventArgs> TagsChanged;

        public GrassErrorTagger(
            ITextBuffer buffer,
            ITextDocumentFactoryService documentFactory = null,
            IServiceProvider serviceProvider = null)
        {
            _buffer = buffer;
            _documentFactory = documentFactory;
            if (serviceProvider != null)
            {
                GrassErrorListManager.Initialize(serviceProvider);
            }

            _buffer.Changed += OnBufferChanged;

            UpdateLocalSymbols(_buffer.CurrentSnapshot);
            ScheduleCheck(_buffer.CurrentSnapshot, initialDelayMs: 50);
        }

        private string TryGetFilePath()
        {
            try
            {
                if (_documentFactory != null && _documentFactory.TryGetTextDocument(_buffer, out ITextDocument doc) && doc != null)
                    return doc.FilePath;

                if (_buffer.Properties.TryGetProperty(typeof(ITextDocument), out ITextDocument propDoc) && propDoc != null)
                    return propDoc.FilePath;
            }
            catch
            {
            }
            return null;
        }

        private void OnBufferChanged(object sender, TextContentChangedEventArgs e)
        {
            if (_disposed) return;
            UpdateLocalSymbols(e.After);
            ScheduleCheck(e.After, initialDelayMs: 350);
        }

        private void UpdateLocalSymbols(ITextSnapshot snapshot)
        {
            string filePath = TryGetFilePath();
            string text = snapshot.GetText();
            var lexer = new GrassLexer(text);
            var tokens = lexer.Tokenize();
            var parser = new GrassParser(tokens, filePath);
            _latestParseResult = parser.Parse();
            _buffer.Properties["GrassLatestParseResult"] = _latestParseResult;
        }

        private void ScheduleCheck(ITextSnapshot snapshot, int initialDelayMs)
        {
            CancellationToken token;
            lock (_stateLock)
            {
                if (_disposed) return;
                _debounceCts?.Cancel();
                _debounceCts?.Dispose();
                _debounceCts = new CancellationTokenSource();
                token = _debounceCts.Token;

                KillActiveProcessLocked();
            }

            string filePath = TryGetFilePath();
            string text = snapshot.GetText();

            System.Threading.Tasks.Task.Run(async () =>
            {
                try
                {
                    if (initialDelayMs > 0)
                    {
                        await System.Threading.Tasks.Task.Delay(initialDelayMs, token).ConfigureAwait(false);
                    }
                    if (token.IsCancellationRequested || _disposed) return;

                    RunSemanticCheck(snapshot, filePath, text, token);
                }
                catch (OperationCanceledException)
                {
                }
                catch
                {
                }
            }, token);
        }

        private void RunSemanticCheck(ITextSnapshot snapshot, string filePath, string text, CancellationToken token)
        {
            string grgPath = GrassExecutionService.FindGrgExecutable(filePath);
            if (string.IsNullOrEmpty(grgPath) || !File.Exists(grgPath))
            {
                // Fallback only if grg.exe binary does not exist on disk at all
                var fallback = _latestParseResult?.Errors ?? new List<GrassSyntaxError>();
                ApplyDiagnostics(snapshot, filePath, fallback, null, token);
                return;
            }

            string tempCheckFile = null;
            bool createdTemp = false;

            try
            {
                string dir = !string.IsNullOrEmpty(filePath)
                    ? Path.GetDirectoryName(filePath)
                    : Path.GetTempPath();

                if (string.IsNullOrEmpty(dir) || !Directory.Exists(dir))
                    dir = Path.GetTempPath();

                tempCheckFile = Path.Combine(dir, $".__grg_check_{Guid.NewGuid():N}.grass");
                File.WriteAllText(tempCheckFile, text, new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
                createdTemp = true;

                if (token.IsCancellationRequested) return;

                var argsBuilder = new StringBuilder();
                argsBuilder.Append($"--check \"{tempCheckFile}\"");
                if (!string.IsNullOrEmpty(filePath))
                {
                    argsBuilder.Append($" --source \"{filePath}\"");
                }

                string normTempPath = NormalizePath(tempCheckFile);
                string normSourcePath = NormalizePath(filePath);
                string normDirPath = NormalizePath(dir);
                string normSystemTemp = NormalizePath(Path.GetTempPath());

                if (!string.IsNullOrEmpty(filePath) &&
                    Directory.Exists(dir) &&
                    !string.Equals(normDirPath, normSystemTemp, StringComparison.OrdinalIgnoreCase))
                {
                    try
                    {
                        foreach (string sibling in Directory.EnumerateFiles(dir, "*.grass", SearchOption.TopDirectoryOnly))
                        {
                            string siblingName = Path.GetFileName(sibling);
                            if (string.IsNullOrEmpty(siblingName) ||
                                siblingName.IndexOf("_grg_check_", StringComparison.OrdinalIgnoreCase) >= 0)
                            {
                                continue;
                            }

                            string normSibling = NormalizePath(sibling);
                            if (string.Equals(normSibling, normTempPath, StringComparison.OrdinalIgnoreCase))
                                continue;
                            if (!string.IsNullOrEmpty(normSourcePath) &&
                                string.Equals(normSibling, normSourcePath, StringComparison.OrdinalIgnoreCase))
                                continue;

                            argsBuilder.Append($" \"{sibling}\"");
                        }
                    }
                    catch
                    {
                    }
                }

                var psi = new ProcessStartInfo
                {
                    FileName = grgPath,
                    Arguments = argsBuilder.ToString(),
                    WorkingDirectory = dir,
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    StandardOutputEncoding = Encoding.UTF8,
                    StandardErrorEncoding = Encoding.UTF8,
                    CreateNoWindow = true
                };

                var outputLines = new List<string>();
                using (var proc = new Process { StartInfo = psi })
                {
                    lock (_stateLock)
                    {
                        if (token.IsCancellationRequested || _disposed) return;
                        _activeCheckProcess = proc;
                    }

                    var outputLock = new object();
                    proc.OutputDataReceived += (s, e) =>
                    {
                        if (!string.IsNullOrWhiteSpace(e.Data))
                        {
                            lock (outputLock) outputLines.Add(e.Data);
                        }
                    };
                    proc.ErrorDataReceived += (s, e) =>
                    {
                        if (!string.IsNullOrWhiteSpace(e.Data))
                        {
                            lock (outputLock) outputLines.Add(e.Data);
                        }
                    };

                    proc.Start();
                    proc.BeginOutputReadLine();
                    proc.BeginErrorReadLine();

                    while (!proc.WaitForExit(50))
                    {
                        if (token.IsCancellationRequested || _disposed)
                        {
                            try { if (!proc.HasExited) proc.Kill(); } catch { }
                            return;
                        }
                    }
                    proc.WaitForExit();

                    lock (_stateLock)
                    {
                        if (_activeCheckProcess == proc)
                            _activeCheckProcess = null;
                    }
                }

                if (token.IsCancellationRequested || _disposed) return;

                var bufferErrors = new List<GrassSyntaxError>();
                var errorListItems = new List<GrassDiagnosticItem>();
                string normTemp = NormalizePath(tempCheckFile);

                foreach (string rawLine in outputLines)
                {
                    Match m = CheckOutputRegex.Match(rawLine.Trim());
                    if (!m.Success) continue;

                    string diagFile = m.Groups[1].Value.Trim();
                    if (!int.TryParse(m.Groups[2].Value, out int lineNum)) lineNum = 1;
                    if (!int.TryParse(m.Groups[3].Value, out int colNum)) colNum = 1;
                    string severity = m.Groups[4].Value.Trim().ToLowerInvariant();
                    string message = m.Groups[5].Value.Trim();

                    string normDiagFile = NormalizePath(diagFile);
                    bool isCurrent = string.Equals(normDiagFile, normTemp, StringComparison.OrdinalIgnoreCase);

                    string displayFilePath = isCurrent
                        ? (!string.IsNullOrEmpty(filePath) ? filePath : "untitled.grass")
                        : diagFile;

                    errorListItems.Add(new GrassDiagnosticItem
                    {
                        FilePath = displayFilePath,
                        Line = lineNum,
                        Column = colNum,
                        Severity = severity,
                        Message = message,
                        IsCurrentFile = isCurrent
                    });

                    if (isCurrent)
                    {
                        ComputeSpanFromLineCol(snapshot, lineNum, colNum, out int start, out int length);
                        bufferErrors.Add(new GrassSyntaxError(message, start, length, lineNum, colNum, severity));
                    }
                    else
                    {
                        // Also surface cross-file import error at line 1 or matching !Module! directive if helpful
                        // Primary error goes to Error List pointing to the imported file.
                    }
                }

                ApplyDiagnostics(snapshot, filePath, bufferErrors, errorListItems, token);
            }
            catch
            {
            }
            finally
            {
                if (createdTemp && !string.IsNullOrEmpty(tempCheckFile))
                {
                    try { File.Delete(tempCheckFile); } catch { }
                }
            }
        }

        private void ApplyDiagnostics(
            ITextSnapshot checkedSnapshot,
            string filePath,
            List<GrassSyntaxError> bufferErrors,
            List<GrassDiagnosticItem> errorListItems,
            CancellationToken token)
        {
            if (token.IsCancellationRequested || _disposed) return;

            lock (_stateLock)
            {
                _latestDiagnostics = bufferErrors ?? new List<GrassSyntaxError>();
            }

            if (errorListItems == null && bufferErrors != null)
            {
                errorListItems = new List<GrassDiagnosticItem>(bufferErrors.Count);
                foreach (var err in bufferErrors)
                {
                    errorListItems.Add(new GrassDiagnosticItem
                    {
                        FilePath = !string.IsNullOrEmpty(filePath) ? filePath : "untitled.grass",
                        Line = err.Line,
                        Column = err.Column,
                        Severity = err.Severity,
                        Message = err.Message,
                        IsCurrentFile = true
                    });
                }
            }

            GrassErrorListManager.UpdateErrors(_buffer, errorListItems);

            ITextSnapshot current = _buffer.CurrentSnapshot;
            TagsChanged?.Invoke(this, new SnapshotSpanEventArgs(new SnapshotSpan(current, 0, current.Length)));
        }

        private static string NormalizePath(string path)
        {
            if (string.IsNullOrEmpty(path)) return string.Empty;
            try { return Path.GetFullPath(path); } catch { return path; }
        }

        private static void ComputeSpanFromLineCol(ITextSnapshot snapshot, int line1Based, int col1Based, out int start, out int length)
        {
            start = 0;
            length = 1;
            if (snapshot == null || snapshot.Length == 0)
            {
                length = 0;
                return;
            }

            int lineIdx = Math.Max(0, Math.Min(line1Based - 1, snapshot.LineCount - 1));
            ITextSnapshotLine line = snapshot.GetLineFromLineNumber(lineIdx);
            int colIdx = Math.Max(0, Math.Min(col1Based - 1, line.Length));

            int pos = line.Start.Position + colIdx;
            if (pos >= snapshot.Length)
            {
                pos = Math.Max(0, snapshot.Length - 1);
            }

            // Expand highlight cleanly over the token at (line, col)
            int end = pos;
            if (line.Length > 0 && colIdx >= line.Length)
            {
                // Highlight the last token on the line if column points at end of line
                int back = line.End.Position;
                while (back > line.Start.Position && char.IsWhiteSpace(snapshot[back - 1]))
                    back--;
                int tokenStart = back;
                while (tokenStart > line.Start.Position && !char.IsWhiteSpace(snapshot[tokenStart - 1]))
                    tokenStart--;
                start = tokenStart;
                length = Math.Max(1, back - tokenStart);
                return;
            }

            if (pos < line.End.Position)
            {
                char ch = snapshot[pos];
                if (ch == '!')
                {
                    end++;
                    while (end < line.End.Position && snapshot[end] != '!' && !char.IsWhiteSpace(snapshot[end]))
                        end++;
                    if (end < line.End.Position && snapshot[end] == '!')
                        end++;
                }
                else if (char.IsLetterOrDigit(ch) || ch == '_')
                {
                    while (end < line.End.Position && (char.IsLetterOrDigit(snapshot[end]) || snapshot[end] == '_'))
                        end++;
                }
                else if (ch == '"')
                {
                    end++;
                    while (end < line.End.Position)
                    {
                        if (snapshot[end] == '\\') { end += 2; continue; }
                        if (snapshot[end] == '"') { end++; break; }
                        end++;
                    }
                    if (end > line.End.Position) end = line.End.Position;
                }
                else
                {
                    end = pos + 1;
                }
            }

            start = pos;
            length = Math.Max(1, end - start);
            if (start + length > snapshot.Length)
                length = Math.Max(0, snapshot.Length - start);
        }

        private void KillActiveProcessLocked()
        {
            if (_activeCheckProcess != null)
            {
                try
                {
                    if (!_activeCheckProcess.HasExited)
                        _activeCheckProcess.Kill();
                }
                catch
                {
                }
                _activeCheckProcess = null;
            }
        }

        public IEnumerable<ITagSpan<IErrorTag>> GetTags(NormalizedSnapshotSpanCollection spans)
        {
            if (spans.Count == 0) yield break;

            List<GrassSyntaxError> diagnostics;
            lock (_stateLock)
            {
                diagnostics = _latestDiagnostics;
            }

            if (diagnostics == null || diagnostics.Count == 0)
                yield break;

            ITextSnapshot snapshot = spans[0].Snapshot;

            foreach (var err in diagnostics)
            {
                if (snapshot.Length == 0) yield break;

                int start = Math.Max(0, Math.Min(err.Start, snapshot.Length - 1));
                int length = Math.Max(1, Math.Min(err.Length, snapshot.Length - start));
                if (length <= 0) continue;

                var errorSpan = new SnapshotSpan(snapshot, start, length);

                bool intersects = false;
                foreach (var span in spans)
                {
                    if (span.IntersectsWith(errorSpan))
                    {
                        intersects = true;
                        break;
                    }
                }

                if (intersects)
                {
                    string errorType = string.Equals(err.Severity, "warning", StringComparison.OrdinalIgnoreCase)
                        ? PredefinedErrorTypeNames.Warning
                        : PredefinedErrorTypeNames.SyntaxError;

                    yield return new TagSpan<IErrorTag>(
                        errorSpan,
                        new ErrorTag(errorType, err.Message));
                }
            }
        }

        public void Dispose()
        {
            if (_disposed) return;
            _disposed = true;

            _buffer.Changed -= OnBufferChanged;
            lock (_stateLock)
            {
                _debounceCts?.Cancel();
                _debounceCts?.Dispose();
                _debounceCts = null;
                KillActiveProcessLocked();
            }
            GrassErrorListManager.ClearErrors(_buffer);
        }
    }
}
