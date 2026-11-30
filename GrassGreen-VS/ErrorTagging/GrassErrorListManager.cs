using System;
using System.Collections.Generic;
using Microsoft.VisualStudio;
using Microsoft.VisualStudio.Shell;
using Microsoft.VisualStudio.Shell.Interop;
using Microsoft.VisualStudio.Text;
using Microsoft.VisualStudio.TextManager.Interop;

namespace GrassGreen.VisualStudio.ErrorTagging
{
    internal sealed class GrassDiagnosticItem
    {
        public string FilePath { get; set; }
        public int Line { get; set; }
        public int Column { get; set; }
        public string Severity { get; set; }
        public string Message { get; set; }
        public bool IsCurrentFile { get; set; }
    }

    internal static class GrassErrorListManager
    {
        private static readonly object SyncLock = new object();
        private static readonly Dictionary<ITextBuffer, List<ErrorTask>> TasksByBuffer = new Dictionary<ITextBuffer, List<ErrorTask>>();
        private static ErrorListProvider _provider;
        private static IServiceProvider _serviceProvider;

        public static void Initialize(IServiceProvider serviceProvider)
        {
            if (serviceProvider == null) return;
            lock (SyncLock)
            {
                if (_serviceProvider == null)
                    _serviceProvider = serviceProvider;
            }
        }

        public static void UpdateErrors(ITextBuffer buffer, List<GrassDiagnosticItem> diagnostics)
        {
            if (buffer == null) return;

            ThreadHelper.JoinableTaskFactory.RunAsync(async () =>
            {
                await ThreadHelper.JoinableTaskFactory.SwitchToMainThreadAsync();
                try
                {
                    IServiceProvider sp = _serviceProvider ?? ServiceProvider.GlobalProvider;
                    if (sp == null) return;

                    if (_provider == null)
                    {
                        _provider = new ErrorListProvider(sp)
                        {
                            ProviderName = "GrassGreen",
                            ProviderGuid = new Guid("9B4D20C1-3A5D-48C6-A28D-5F14D24C00A1")
                        };
                    }

                    if (TasksByBuffer.TryGetValue(buffer, out var existing))
                    {
                        foreach (var oldTask in existing)
                        {
                            _provider.Tasks.Remove(oldTask);
                        }
                        existing.Clear();
                    }
                    else
                    {
                        existing = new List<ErrorTask>();
                        TasksByBuffer[buffer] = existing;
                    }

                    if (diagnostics != null)
                    {
                        foreach (var diag in diagnostics)
                        {
                            var task = new ErrorTask
                            {
                                Category = TaskCategory.BuildCompile,
                                ErrorCategory = MapSeverity(diag.Severity),
                                Text = diag.Message,
                                Document = diag.FilePath,
                                Line = Math.Max(0, diag.Line - 1),
                                Column = Math.Max(0, diag.Column - 1)
                            };
                            task.Navigate += OnTaskNavigate;
                            existing.Add(task);
                            _provider.Tasks.Add(task);
                        }
                    }

                    _provider.Refresh();
                }
                catch
                {
                    // Не роняем UI при гонках закрытия студии
                }
            });
        }

        public static void ClearErrors(ITextBuffer buffer)
        {
            if (buffer == null) return;
            UpdateErrors(buffer, null);
            lock (SyncLock)
            {
                TasksByBuffer.Remove(buffer);
            }
        }

        private static TaskErrorCategory MapSeverity(string severity)
        {
            if (string.Equals(severity, "warning", StringComparison.OrdinalIgnoreCase))
                return TaskErrorCategory.Warning;
            if (string.Equals(severity, "note", StringComparison.OrdinalIgnoreCase) ||
                string.Equals(severity, "info", StringComparison.OrdinalIgnoreCase))
                return TaskErrorCategory.Message;
            return TaskErrorCategory.Error;
        }

        private static void OnTaskNavigate(object sender, EventArgs e)
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            if (!(sender is ErrorTask task) || string.IsNullOrEmpty(task.Document))
                return;

            try
            {
                IServiceProvider sp = _serviceProvider ?? ServiceProvider.GlobalProvider;
                if (sp == null) return;

                Guid logicalView = VSConstants.LOGVIEWID_Code;
                VsShellUtilities.OpenDocument(sp, task.Document, logicalView, out _, out _, out IVsWindowFrame frame, out IVsTextView textView);
                frame?.Show();

                if (textView != null)
                {
                    int line = Math.Max(0, task.Line);
                    int col = Math.Max(0, task.Column);
                    textView.SetCaretPos(line, col);
                    textView.CenterLines(line, 1);
                }
            }
            catch
            {
            }
        }
    }
}
