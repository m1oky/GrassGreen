using System;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Threading.Tasks;
using Microsoft.VisualStudio.Shell;
using Microsoft.VisualStudio.Shell.Interop;
using Task = System.Threading.Tasks.Task;

namespace GrassGreen.VisualStudio.Execution
{
    public static class GrassExecutionService
    {
        private static readonly Guid OutputPaneGuid = new Guid("4A7E0041-0678-4D05-8D8C-7C4550186BC2");
        private static readonly object OutputLock = new object();

        public static string GetActiveDocumentFilePath()
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            try
            {
                var dte = Package.GetGlobalService(typeof(EnvDTE.DTE)) as EnvDTE.DTE;
                return dte?.ActiveDocument?.FullName;
            }
            catch
            {
                return null;
            }
        }

        public static string GetActiveGrassFilePath()
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            try
            {
                string fullName = GetActiveDocumentFilePath();
                if (!string.IsNullOrEmpty(fullName) &&
                    (fullName.EndsWith(".grass", StringComparison.OrdinalIgnoreCase) ||
                     string.Equals(Path.GetFileName(fullName), "grass.toml", StringComparison.OrdinalIgnoreCase)))
                {
                    return fullName;
                }
            }
            catch
            {
            }
            return null;
        }

        public static string GetSolutionDirectory()
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            try
            {
                var dte = Package.GetGlobalService(typeof(EnvDTE.DTE)) as EnvDTE.DTE;
                string slnPath = dte?.Solution?.FullName;
                if (!string.IsNullOrEmpty(slnPath))
                    return Path.GetDirectoryName(slnPath);
            }
            catch
            {
            }
            return null;
        }

        public static bool IsGrassProjectContextAvailable()
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            if (!string.IsNullOrEmpty(GetActiveGrassFilePath()))
                return true;

            string activeDoc = GetActiveDocumentFilePath();
            string slnDir = GetSolutionDirectory();
            if (TryFindProjectRoot(activeDoc, slnDir, out string rootDir, out bool hasToml))
            {
                if (hasToml) return true;
                try
                {
                    if (!string.IsNullOrEmpty(rootDir) && Directory.GetFiles(rootDir, "*.grass", SearchOption.TopDirectoryOnly).Length > 0)
                        return true;
                }
                catch
                {
                }
            }
            return false;
        }

        public static int SaveAllOpenGrassDocuments()
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            int savedCount = 0;
            try
            {
                var dte = Package.GetGlobalService(typeof(EnvDTE.DTE)) as EnvDTE.DTE;
                if (dte?.Documents == null) return 0;

                foreach (EnvDTE.Document doc in dte.Documents)
                {
                    try
                    {
                        string path = doc?.FullName;
                        if (string.IsNullOrEmpty(path)) continue;

                        bool isRelevant = path.EndsWith(".grass", StringComparison.OrdinalIgnoreCase) ||
                                          string.Equals(Path.GetFileName(path), "grass.toml", StringComparison.OrdinalIgnoreCase);

                        if (isRelevant && !doc.Saved)
                        {
                            doc.Save();
                            savedCount++;
                        }
                    }
                    catch (Exception ex)
                    {
                        Log($"Предупреждение при сохранении '{doc?.Name}': {ex.Message}");
                    }
                }
            }
            catch (Exception ex)
            {
                Log("Предупреждение при сохранении открытых документов: " + ex.Message);
            }
            return savedCount;
        }

        public static bool TryFindProjectRoot(string activeFilePath, string solutionDir, out string workingDir, out bool hasGrassToml)
        {
            workingDir = null;
            hasGrassToml = false;

            // 1. Walk upwards from active file directory looking for grass.toml
            if (!string.IsNullOrEmpty(activeFilePath))
            {
                try
                {
                    string dir = Path.GetDirectoryName(activeFilePath);
                    string startDir = dir;
                    while (!string.IsNullOrEmpty(dir))
                    {
                        if (File.Exists(Path.Combine(dir, "grass.toml")))
                        {
                            workingDir = dir;
                            hasGrassToml = true;
                            return true;
                        }
                        dir = Directory.GetParent(dir)?.FullName;
                    }

                    // Check solution directory for grass.toml
                    if (!string.IsNullOrEmpty(solutionDir) && File.Exists(Path.Combine(solutionDir, "grass.toml")))
                    {
                        workingDir = solutionDir;
                        hasGrassToml = true;
                        return true;
                    }

                    workingDir = startDir;
                    hasGrassToml = false;
                    return !string.IsNullOrEmpty(workingDir);
                }
                catch
                {
                }
            }

            // 2. Fallback to solution directory
            if (!string.IsNullOrEmpty(solutionDir) && Directory.Exists(solutionDir))
            {
                workingDir = solutionDir;
                hasGrassToml = File.Exists(Path.Combine(solutionDir, "grass.toml"));
                return true;
            }

            return false;
        }

        public static void Log(string message, bool timestamp = true)
        {
            if (message == null) return;
            ThreadHelper.JoinableTaskFactory.RunAsync(async () =>
            {
                await ThreadHelper.JoinableTaskFactory.SwitchToMainThreadAsync();
                try
                {
                    var outWindow = Package.GetGlobalService(typeof(SVsOutputWindow)) as IVsOutputWindow;
                    if (outWindow == null)
                        outWindow = await AsyncServiceProvider.GlobalProvider.GetServiceAsync(typeof(SVsOutputWindow)) as IVsOutputWindow;
                    if (outWindow == null) return;

                    Guid paneGuid = OutputPaneGuid;
                    outWindow.GetPane(ref paneGuid, out IVsOutputWindowPane pane);
                    if (pane == null)
                    {
                        outWindow.CreatePane(ref paneGuid, "GrassGreen", 1, 1);
                        outWindow.GetPane(ref paneGuid, out pane);
                    }

                    if (pane != null)
                    {
                        pane.Activate();
                        string line = timestamp ? $"[{DateTime.Now:HH:mm:ss}] {message}\n" : $"{message}\n";
                        pane.OutputStringThreadSafe(line);
                    }
                }
                catch
                {
                }
            });
        }

        public static string FindGrgExecutable(string sourcePath = null)
        {
            // 1. Standard installation C:\GrassGreen\bin\grg.exe
            string defaultGrg = @"C:\GrassGreen\bin\grg.exe";
            if (File.Exists(defaultGrg)) return defaultGrg;

            // 2. Search parent directories for bin\grg.exe or grg.exe
            if (!string.IsNullOrEmpty(sourcePath))
            {
                try
                {
                    string currentDir = Directory.Exists(sourcePath) ? sourcePath : Path.GetDirectoryName(sourcePath);
                    while (!string.IsNullOrEmpty(currentDir))
                    {
                        string candidateBin = Path.Combine(currentDir, "bin", "grg.exe");
                        if (File.Exists(candidateBin)) return candidateBin;

                        string candidateRoot = Path.Combine(currentDir, "grg.exe");
                        if (File.Exists(candidateRoot)) return candidateRoot;

                        currentDir = Directory.GetParent(currentDir)?.FullName;
                    }
                }
                catch
                {
                }
            }

            // 3. Search PATH for grg.exe
            string pathEnv = Environment.GetEnvironmentVariable("PATH");
            if (!string.IsNullOrEmpty(pathEnv))
            {
                foreach (string p in pathEnv.Split(';'))
                {
                    string clean = p.Trim();
                    if (string.IsNullOrEmpty(clean)) continue;
                    try
                    {
                        string checkGrg = Path.Combine(clean, "grg.exe");
                        if (File.Exists(checkGrg)) return checkGrg;
                    }
                    catch
                    {
                    }
                }
            }

            return null;
        }

        public static string FindGrassCompiler(string sourceFilePath)
        {
            return FindGrgExecutable(sourceFilePath) ?? "grg.exe";
        }

        public static Task<bool> BuildActiveFileAsync()
        {
            return ExecuteProjectCommandAsync(runAfterBuild: false);
        }

        public static Task RunActiveFileAsync()
        {
            return ExecuteProjectCommandAsync(runAfterBuild: true);
        }

        public static async Task<bool> ExecuteProjectCommandAsync(bool runAfterBuild)
        {
            await ThreadHelper.JoinableTaskFactory.SwitchToMainThreadAsync();

            SaveAllOpenGrassDocuments();

            string activeDocPath = GetActiveGrassFilePath() ?? GetActiveDocumentFilePath();
            string solutionDir = GetSolutionDirectory();

            if (!TryFindProjectRoot(activeDocPath, solutionDir, out string workingDir, out bool hasGrassToml))
            {
                Log("Ошибка: не найдена папка проекта GrassGreen (.grass или grass.toml).");
                return false;
            }

            string grgExe = FindGrgExecutable(activeDocPath ?? workingDir) ?? "grg.exe";
            string args = hasGrassToml
                ? (runAfterBuild ? "build -r" : "build")
                : (runAfterBuild ? "--all -r" : "--all");

            Log($"=== GrassGreen: {grgExe} {args} (cwd: {workingDir}) ===");

            var psi = new ProcessStartInfo
            {
                FileName = grgExe,
                Arguments = args,
                WorkingDirectory = workingDir,
                UseShellExecute = false,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                StandardOutputEncoding = Encoding.UTF8,
                StandardErrorEncoding = Encoding.UTF8,
                CreateNoWindow = true
            };

            return await Task.Run(() =>
            {
                try
                {
                    using (var proc = new Process { StartInfo = psi })
                    {
                        proc.OutputDataReceived += (s, e) =>
                        {
                            if (e.Data != null)
                            {
                                lock (OutputLock)
                                {
                                    Log(e.Data, timestamp: false);
                                }
                            }
                        };
                        proc.ErrorDataReceived += (s, e) =>
                        {
                            if (e.Data != null)
                            {
                                lock (OutputLock)
                                {
                                    Log(e.Data, timestamp: false);
                                }
                            }
                        };

                        proc.Start();
                        proc.BeginOutputReadLine();
                        proc.BeginErrorReadLine();
                        proc.WaitForExit();

                        Log($"=== Завершено с кодом {proc.ExitCode} ===");
                        return proc.ExitCode == 0;
                    }
                }
                catch (Exception ex)
                {
                    Log($"Ошибка запуска '{grgExe}': {ex.Message}");
                    return false;
                }
            });
        }
    }
}
