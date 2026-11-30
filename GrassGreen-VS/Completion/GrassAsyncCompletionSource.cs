using System;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.VisualStudio.Core.Imaging;
using Microsoft.VisualStudio.Imaging;
using Microsoft.VisualStudio.Language.Intellisense.AsyncCompletion;
using Microsoft.VisualStudio.Language.Intellisense.AsyncCompletion.Data;
using Microsoft.VisualStudio.Text;
using Microsoft.VisualStudio.Text.Adornments;
using GrassGreen.VisualStudio.Constants;
using GrassGreen.VisualStudio.Parser;

namespace GrassGreen.VisualStudio.Completion
{
    public class GrassAsyncCompletionSource : IAsyncCompletionSource
    {
        private readonly ITextDocumentFactoryService _documentFactory;

        private static ImageElement CreateIcon(Microsoft.VisualStudio.Imaging.Interop.ImageMoniker moniker)
        {
            return new ImageElement(new ImageId(moniker.Guid, moniker.Id));
        }

        private static readonly ImageElement KeywordIcon = CreateIcon(KnownMonikers.IntellisenseKeyword);
        private static readonly ImageElement DirectiveIcon = CreateIcon(KnownMonikers.Module);
        private static readonly ImageElement TypeIcon = CreateIcon(KnownMonikers.ClassPublic);
        private static readonly ImageElement EnumIcon = CreateIcon(KnownMonikers.EnumerationPublic);
        private static readonly ImageElement EnumItemIcon = CreateIcon(KnownMonikers.EnumerationItemPublic);
        private static readonly ImageElement FunctionIcon = CreateIcon(KnownMonikers.Method);
        private static readonly ImageElement VariableIcon = CreateIcon(KnownMonikers.LocalVariable);
        private static readonly ImageElement ConstantIcon = CreateIcon(KnownMonikers.Constant);
        private static readonly ImageElement StreamIcon = CreateIcon(KnownMonikers.Property);
        private static readonly ImageElement FieldIcon = CreateIcon(KnownMonikers.Field);

        public GrassAsyncCompletionSource() : this(null)
        {
        }

        public GrassAsyncCompletionSource(ITextDocumentFactoryService documentFactory)
        {
            _documentFactory = documentFactory;
        }

        public CompletionStartData InitializeCompletion(CompletionTrigger trigger, SnapshotPoint triggerLocation, CancellationToken token)
        {
            if (IsInsideStringOrComment(triggerLocation))
            {
                return CompletionStartData.DoesNotParticipateInCompletion;
            }

            if (trigger.Reason == CompletionTriggerReason.Invoke)
            {
                SnapshotSpan span = FindApplicableSpan(triggerLocation);
                return new CompletionStartData(CompletionParticipation.ProvidesItems, span);
            }

            if (trigger.Reason == CompletionTriggerReason.Insertion)
            {
                char ch = trigger.Character;

                if (char.IsWhiteSpace(ch) || ch == ';' || ch == '{' || ch == '}' || ch == '(' || ch == ')' || ch == '[' || ch == ']' || ch == ',')
                {
                    return CompletionStartData.DoesNotParticipateInCompletion;
                }

                if (ch == ':')
                {
                    // Trigger on "::" for Enum::MEMBER
                    if (triggerLocation.Position >= 2 && triggerLocation.Snapshot[triggerLocation.Position - 2] == ':')
                    {
                        SnapshotSpan span = FindApplicableSpan(triggerLocation);
                        return new CompletionStartData(CompletionParticipation.ProvidesItems, span);
                    }
                    return CompletionStartData.DoesNotParticipateInCompletion;
                }

                if (char.IsLetter(ch) || ch == '_' || ch == '.' || ch == '!')
                {
                    SnapshotSpan span = FindApplicableSpan(triggerLocation);
                    return new CompletionStartData(CompletionParticipation.ProvidesItems, span);
                }

                if (char.IsDigit(ch) && triggerLocation.Position > 1)
                {
                    char prev = triggerLocation.Snapshot[triggerLocation.Position - 2];
                    if (char.IsLetter(prev) || prev == '_')
                    {
                        SnapshotSpan span = FindApplicableSpan(triggerLocation);
                        return new CompletionStartData(CompletionParticipation.ProvidesItems, span);
                    }
                }

                return CompletionStartData.DoesNotParticipateInCompletion;
            }

            if (trigger.Reason == CompletionTriggerReason.Backspace || trigger.Reason == CompletionTriggerReason.Deletion)
            {
                if (triggerLocation.Position > 0)
                {
                    char prev = triggerLocation.Snapshot[triggerLocation.Position - 1];
                    if (char.IsLetterOrDigit(prev) || prev == '_' || prev == '.' || prev == '!' || prev == ':')
                    {
                        SnapshotSpan span = FindApplicableSpan(triggerLocation);
                        return new CompletionStartData(CompletionParticipation.ProvidesItems, span);
                    }
                }
            }

            return CompletionStartData.DoesNotParticipateInCompletion;
        }

        private string TryGetFilePath(ITextBuffer buffer)
        {
            try
            {
                if (_documentFactory != null && _documentFactory.TryGetTextDocument(buffer, out ITextDocument doc) && doc != null)
                    return doc.FilePath;
                if (buffer.Properties.TryGetProperty(typeof(ITextDocument), out ITextDocument propDoc) && propDoc != null)
                    return propDoc.FilePath;
            }
            catch
            {
            }
            return null;
        }

        public Task<CompletionContext> GetCompletionContextAsync(
            IAsyncCompletionSession session,
            CompletionTrigger trigger,
            SnapshotPoint triggerLocation,
            SnapshotSpan applicableToSpan,
            CancellationToken token)
        {
            var builder = ImmutableArray.CreateBuilder<CompletionItem>();
            ITextSnapshot snapshot = triggerLocation.Snapshot;
            ITextBuffer buffer = snapshot.TextBuffer;
            string currentFilePath = TryGetFilePath(buffer);

            GrassParseResult parseResult = null;
            if (buffer.Properties.TryGetProperty("GrassLatestParseResult", out GrassParseResult res) && res != null)
            {
                parseResult = res;
            }
            else
            {
                var lexer = new GrassLexer(snapshot.GetText());
                var tokens = lexer.Tokenize();
                var parser = new GrassParser(tokens, currentFilePath);
                parseResult = parser.Parse();
            }

            WorkspaceIndexResult workspaceIndex = GrassWorkspaceSymbolIndex.Collect(currentFilePath);

            // Detect member access ('.' or '::')
            int spanStart = applicableToSpan.Start.Position;
            bool isDoubleColonAccess = spanStart >= 2 && snapshot[spanStart - 1] == ':' && snapshot[spanStart - 2] == ':';
            bool isDotAccess = !isDoubleColonAccess && spanStart > 0 && snapshot[spanStart - 1] == '.';

            if (isDotAccess || isDoubleColonAccess)
            {
                int accessPos = isDoubleColonAccess ? spanStart - 2 : spanStart - 1;
                ExtractReceiverExpression(snapshot, accessPos, out string targetObj, out bool isIndexedElement);
                AddMemberCompletions(builder, targetObj, isIndexedElement, isDoubleColonAccess, parseResult, workspaceIndex, triggerLocation.Position);
                return Task.FromResult(new CompletionContext(builder.ToImmutable()));
            }

            bool isTypingDirective = applicableToSpan.Length > 0 && applicableToSpan.GetText().StartsWith("!", StringComparison.Ordinal);

            int caretPos = triggerLocation.Position;
            GrassSymbol activeFunc = FindEnclosingFunction(parseResult, caretPos);
            GrassSymbol activeStruct = FindEnclosingStruct(parseResult, caretPos);

            var seenSymbols = new HashSet<string>(StringComparer.Ordinal);

            // 1. Current buffer symbols (locals, params, class fields/methods, functions, classes, enums)
            if (parseResult?.Symbols != null)
            {
                foreach (var sym in parseResult.Symbols)
                {
                    if (sym.Kind == GrassSymbolKind.Parameter)
                    {
                        if (sym.Start < caretPos && activeFunc != null && sym.ScopeName == activeFunc.Name && seenSymbols.Add(sym.Name))
                        {
                            AddSymbolItem(builder, sym, "00_" + sym.Name, VariableIcon, "(parameter)");
                        }
                    }
                    else if (sym.Kind == GrassSymbolKind.Variable)
                    {
                        if (sym.Start >= caretPos) continue;
                        if (activeFunc != null && sym.ScopeName == activeFunc.Name && seenSymbols.Add(sym.Name))
                        {
                            AddSymbolItem(builder, sym, "00_" + sym.Name, VariableIcon, "(local)");
                        }
                        else if (sym.ScopeName == "global" && seenSymbols.Add(sym.Name))
                        {
                            AddSymbolItem(builder, sym, "01_" + sym.Name, VariableIcon, "(global)");
                        }
                    }
                    else if (sym.Kind == GrassSymbolKind.Function && sym.ScopeName == "global")
                    {
                        if (activeFunc != null && activeFunc.Name == "main" && sym.Name == "main") continue;
                        if (seenSymbols.Add(sym.Name))
                        {
                            AddSymbolItem(builder, sym, "02_" + sym.Name, FunctionIcon, "()");
                        }
                    }
                    else if (sym.Kind == GrassSymbolKind.Struct)
                    {
                        if (seenSymbols.Add(sym.Name))
                        {
                            AddSymbolItem(builder, sym, "03_" + sym.Name, TypeIcon, $"({sym.TypeName})");
                        }
                    }
                    else if (sym.Kind == GrassSymbolKind.Enum)
                    {
                        if (seenSymbols.Add(sym.Name))
                        {
                            AddSymbolItem(builder, sym, "03_" + sym.Name, EnumIcon, "(enum)");
                        }
                    }
                }
            }

            // Inside a class/struct method, also suggest fields and methods of current class directly
            if (activeStruct != null)
            {
                foreach (var f in activeStruct.Fields)
                {
                    if (seenSymbols.Add(f.Name))
                    {
                        var item = new CompletionItem(f.Name, this, FieldIcon, ImmutableArray<CompletionFilter>.Empty, $" (field) : {f.TypeName}", f.Name, "00_" + f.Name, f.Name, ImmutableArray<ImageElement>.Empty);
                        item.Properties.AddProperty("GrassDescription", $"Поле {activeStruct.Name}: {f.TypeName} {f.Name}");
                        builder.Add(item);
                    }
                }
                foreach (var m in activeStruct.Methods)
                {
                    if (m.Name != activeStruct.Name && seenSymbols.Add(m.Name))
                    {
                        string p = string.Join(", ", m.Parameters);
                        var item = new CompletionItem(m.Name, this, FunctionIcon, ImmutableArray<CompletionFilter>.Empty, $"({p}) : {m.ReturnType}", m.Name, "01_" + m.Name, m.Name, ImmutableArray<ImageElement>.Empty);
                        item.Properties.AddProperty("GrassDescription", $"Метод {activeStruct.Name}: {m.GetSignature()}");
                        builder.Add(item);
                    }
                }
            }

            // 2. Symbols from all *.grass files in project directory and C:\GrassGreen\stdlib\*.grass
            foreach (var sym in workspaceIndex.Symbols)
            {
                if (!seenSymbols.Add(sym.Name)) continue;
                if (sym.Kind == GrassSymbolKind.Function)
                    AddSymbolItem(builder, sym, "02_" + sym.Name, FunctionIcon, "()");
                else if (sym.Kind == GrassSymbolKind.Struct)
                    AddSymbolItem(builder, sym, "03_" + sym.Name, TypeIcon, $"({sym.TypeName})");
                else if (sym.Kind == GrassSymbolKind.Enum)
                    AddSymbolItem(builder, sym, "03_" + sym.Name, EnumIcon, "(enum)");
                else if (sym.Kind == GrassSymbolKind.Variable)
                    AddSymbolItem(builder, sym, "01_" + sym.Name, VariableIcon, "(global)");
            }

            // 3. Primitive & built-in Types (03_)
            foreach (var ty in GrassLanguageData.Types)
            {
                if (!seenSymbols.Add(ty)) continue;
                var item = new CompletionItem(
                    displayText: ty,
                    source: this,
                    icon: TypeIcon,
                    filters: ImmutableArray<CompletionFilter>.Empty,
                    suffix: " (type)",
                    insertText: ty,
                    sortText: "03_" + ty,
                    filterText: ty,
                    attributeIcons: ImmutableArray<ImageElement>.Empty);
                item.Properties.AddProperty("GrassDescription", $"Тип данных GrassGreen: {ty}");
                builder.Add(item);
            }

            // 4. Keywords (04_)
            foreach (var kw in GrassLanguageData.Keywords)
            {
                if (!seenSymbols.Add(kw)) continue;
                var item = new CompletionItem(
                    displayText: kw,
                    source: this,
                    icon: KeywordIcon,
                    filters: ImmutableArray<CompletionFilter>.Empty,
                    suffix: " (keyword)",
                    insertText: kw,
                    sortText: "04_" + kw,
                    filterText: kw,
                    attributeIcons: ImmutableArray<ImageElement>.Empty);
                item.Properties.AddProperty("GrassDescription", $"Ключевое слово GrassGreen: {kw}");
                builder.Add(item);
            }

            // 5. Streams (05_)
            foreach (var st in GrassLanguageData.Streams)
            {
                if (!seenSymbols.Add(st)) continue;
                var item = new CompletionItem(
                    displayText: st,
                    source: this,
                    icon: StreamIcon,
                    filters: ImmutableArray<CompletionFilter>.Empty,
                    suffix: " (stream)",
                    insertText: st,
                    sortText: "05_" + st,
                    filterText: st,
                    attributeIcons: ImmutableArray<ImageElement>.Empty);
                item.Properties.AddProperty("GrassDescription", $"Потоковый ввод-вывод GrassGreen: {st}");
                builder.Add(item);
            }

            // 6. Built-in functions (core + included modules) (06_)
            HashSet<string> incMods = parseResult?.IncludedModules ?? new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var fn in GrassLanguageData.BuiltinFunctions)
            {
                if (fn.Module == "core" || GrassLanguageData.IsModuleIncluded(fn.Module, incMods))
                {
                    if (!seenSymbols.Add(fn.Name)) continue;
                    var item = new CompletionItem(
                        displayText: fn.Name,
                        source: this,
                        icon: FunctionIcon,
                        filters: ImmutableArray<CompletionFilter>.Empty,
                        suffix: "()",
                        insertText: fn.Name,
                        sortText: "06_" + fn.Name,
                        filterText: fn.Name,
                        attributeIcons: ImmutableArray<ImageElement>.Empty);
                    item.Properties.AddProperty("GrassDescription", $"Встроенная функция [{fn.Module}]: {fn.Signature}\n\n{fn.Documentation}");
                    builder.Add(item);
                }
            }

            // 7. Directives (built-in + discovered *.grass in project & stdlib)
            string dirSortPrefix = isTypingDirective ? "00_" : "07_";
            var seenDirs = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var mod in GrassLanguageData.Modules)
            {
                if (!seenDirs.Add(mod.Name)) continue;
                var item = new CompletionItem(
                    displayText: mod.Name,
                    source: this,
                    icon: DirectiveIcon,
                    filters: ImmutableArray<CompletionFilter>.Empty,
                    suffix: " (module)",
                    insertText: mod.Name,
                    sortText: dirSortPrefix + mod.Name,
                    filterText: mod.Name,
                    attributeIcons: ImmutableArray<ImageElement>.Empty);
                item.Properties.AddProperty("GrassDescription", $"Директива модуля GrassGreen:\n{mod.Name}\n\n{mod.Documentation}");
                builder.Add(item);
            }
            foreach (var discDir in workspaceIndex.DiscoveredDirectives)
            {
                if (!seenDirs.Add(discDir)) continue;
                var item = new CompletionItem(
                    displayText: discDir,
                    source: this,
                    icon: DirectiveIcon,
                    filters: ImmutableArray<CompletionFilter>.Empty,
                    suffix: " (file module)",
                    insertText: discDir,
                    sortText: dirSortPrefix + discDir,
                    filterText: discDir,
                    attributeIcons: ImmutableArray<ImageElement>.Empty);
                item.Properties.AddProperty("GrassDescription", $"Модуль проекта / stdlib: {discDir}");
                builder.Add(item);
            }

            // 8. Constants (08_)
            foreach (var c in GrassLanguageData.Constants)
            {
                if (!seenSymbols.Add(c)) continue;
                var item = new CompletionItem(
                    displayText: c,
                    source: this,
                    icon: ConstantIcon,
                    filters: ImmutableArray<CompletionFilter>.Empty,
                    suffix: " (constant)",
                    insertText: c,
                    sortText: "08_" + c,
                    filterText: c,
                    attributeIcons: ImmutableArray<ImageElement>.Empty);
                item.Properties.AddProperty("GrassDescription", $"Константа: {c}");
                builder.Add(item);
            }

            return Task.FromResult(new CompletionContext(builder.ToImmutable()));
        }

        public Task<object> GetDescriptionAsync(IAsyncCompletionSession session, CompletionItem item, CancellationToken token)
        {
            if (item.Properties.TryGetProperty("GrassDescription", out string desc))
            {
                return Task.FromResult<object>(desc);
            }
            return Task.FromResult<object>(item.DisplayText);
        }

        private static void ExtractReceiverExpression(ITextSnapshot snapshot, int accessPos, out string identifier, out bool isIndexedElement)
        {
            identifier = null;
            isIndexedElement = false;

            int end = accessPos;
            while (end > 0 && char.IsWhiteSpace(snapshot[end - 1]))
                end--;

            if (end > 0 && snapshot[end - 1] == ']')
            {
                isIndexedElement = true;
                int depth = 1;
                end--;
                while (end > 0 && depth > 0)
                {
                    if (snapshot[end - 1] == ']') depth++;
                    else if (snapshot[end - 1] == '[') depth--;
                    end--;
                }
                while (end > 0 && char.IsWhiteSpace(snapshot[end - 1]))
                    end--;
            }

            int start = end;
            while (start > 0 && (char.IsLetterOrDigit(snapshot[start - 1]) || snapshot[start - 1] == '_'))
                start--;

            if (end > start)
                identifier = snapshot.GetText(start, end - start);
        }

        private static GrassSymbol FindEnclosingFunction(GrassParseResult parseResult, int caretPos)
        {
            if (parseResult?.Symbols == null) return null;
            foreach (var sym in parseResult.Symbols)
            {
                if (sym.Kind == GrassSymbolKind.Function && sym.ScopeName == "global" && sym.BodyStart > 0 && sym.BodyEnd > 0)
                {
                    if (caretPos >= sym.BodyStart && caretPos <= sym.BodyEnd)
                        return sym;
                }
            }
            return null;
        }

        private static GrassSymbol FindEnclosingStruct(GrassParseResult parseResult, int caretPos)
        {
            if (parseResult?.Structs == null) return null;
            foreach (var kvp in parseResult.Structs)
            {
                if (kvp.Value.BodyStart > 0 && kvp.Value.BodyEnd > 0 && caretPos >= kvp.Value.BodyStart && caretPos <= kvp.Value.BodyEnd)
                    return kvp.Value;
            }
            return null;
        }

        private static GrassSymbol FindEnumDefinition(string enumName, GrassParseResult local, WorkspaceIndexResult workspace)
        {
            if (string.IsNullOrEmpty(enumName)) return null;
            if (local?.Enums != null && local.Enums.TryGetValue(enumName, out var e1)) return e1;
            if (workspace?.Enums != null && workspace.Enums.TryGetValue(enumName, out var e2)) return e2;
            return null;
        }

        private static GrassSymbol FindStructDefinition(string structName, GrassParseResult local, WorkspaceIndexResult workspace)
        {
            if (string.IsNullOrEmpty(structName)) return null;
            string clean = CleanTypeName(structName);
            if (local?.Structs != null && local.Structs.TryGetValue(clean, out var s1)) return s1;
            if (workspace?.Structs != null && workspace.Structs.TryGetValue(clean, out var s2)) return s2;
            return null;
        }

        private static string CleanTypeName(string typeName)
        {
            if (string.IsNullOrEmpty(typeName)) return string.Empty;
            string s = typeName.Trim().TrimEnd('*').Trim();
            int nsIdx = s.LastIndexOf("::", StringComparison.Ordinal);
            if (nsIdx >= 0) s = s.Substring(nsIdx + 2);
            return s;
        }

        private static bool IsVectorType(string typeName, out string elemType)
        {
            elemType = null;
            if (string.IsNullOrEmpty(typeName)) return false;
            string clean = typeName.Trim().TrimEnd('*').Trim();
            if (clean.Equals("array", StringComparison.OrdinalIgnoreCase) ||
                clean.Equals("vec", StringComparison.OrdinalIgnoreCase) ||
                clean.Equals("vector", StringComparison.OrdinalIgnoreCase))
            {
                return true;
            }

            if (clean.StartsWith("vec<", StringComparison.Ordinal) || clean.StartsWith("vector<", StringComparison.Ordinal))
            {
                int lt = clean.IndexOf('<');
                int gt = clean.LastIndexOf('>');
                if (lt >= 0 && gt > lt)
                {
                    elemType = clean.Substring(lt + 1, gt - lt - 1).Trim();
                }
                return true;
            }
            return false;
        }

        private static string ResolveVariableType(string varName, GrassParseResult local, WorkspaceIndexResult workspace, int caretPos)
        {
            if (string.IsNullOrEmpty(varName)) return null;

            GrassSymbol enclosingStruct = FindEnclosingStruct(local, caretPos);
            if (local?.Symbols != null)
            {
                // Prefer closest symbol in current function/scope before global
                GrassSymbol match = null;
                foreach (var s in local.Symbols)
                {
                    if ((s.Kind == GrassSymbolKind.Variable || s.Kind == GrassSymbolKind.Parameter) &&
                        string.Equals(s.Name, varName, StringComparison.Ordinal) &&
                        s.Start <= caretPos)
                    {
                        match = s;
                    }
                }
                if (match != null) return match.TypeName;
            }

            if (enclosingStruct != null)
            {
                var field = enclosingStruct.Fields.Find(f => string.Equals(f.Name, varName, StringComparison.Ordinal));
                if (field != null) return field.TypeName;
            }

            if (workspace?.Symbols != null)
            {
                foreach (var s in workspace.Symbols)
                {
                    if (s.Kind == GrassSymbolKind.Variable && string.Equals(s.Name, varName, StringComparison.Ordinal))
                        return s.TypeName;
                }
            }

            return null;
        }

        private void AddMemberCompletions(
            ImmutableArray<CompletionItem>.Builder builder,
            string targetObj,
            bool isIndexedElement,
            bool isDoubleColonAccess,
            GrassParseResult parseResult,
            WorkspaceIndexResult workspaceIndex,
            int caretPos)
        {
            if (string.IsNullOrEmpty(targetObj)) return;

            // 1. Enum values: e.g. TokenType.NUMBER or TokenType::NUMBER
            GrassSymbol enumDef = FindEnumDefinition(targetObj, parseResult, workspaceIndex);
            if (enumDef != null)
            {
                for (int i = 0; i < enumDef.EnumValues.Count; i++)
                {
                    string valName = enumDef.EnumValues[i];
                    var item = new CompletionItem(
                        displayText: valName,
                        source: this,
                        icon: EnumItemIcon,
                        filters: ImmutableArray<CompletionFilter>.Empty,
                        suffix: $" ({enumDef.Name})",
                        insertText: valName,
                        sortText: $"00_{i:D4}_{valName}",
                        filterText: valName,
                        attributeIcons: ImmutableArray<ImageElement>.Empty);
                    item.Properties.AddProperty("GrassDescription", $"Элемент перечисления {enumDef.Name}.{valName}");
                    builder.Add(item);
                }
                return;
            }

            if (isDoubleColonAccess)
                return;

            // 2. input.getline
            if (targetObj.Equals("input", StringComparison.OrdinalIgnoreCase))
            {
                var item = new CompletionItem("getline", this, FunctionIcon, ImmutableArray<CompletionFilter>.Empty, "(prompt, target)", "getline", "00_getline", "getline", ImmutableArray<ImageElement>.Empty);
                item.Properties.AddProperty("GrassDescription", "input.getline(prompt, target_var)\nСчитывание строки целиком вместе с пробелами до нажатия Enter.");
                builder.Add(item);
                return;
            }

            string resolvedType = ResolveVariableType(targetObj, parseResult, workspaceIndex, caretPos);

            // Handle indexed element access: tokens[i]. -> unwrap vec<Token> to Token
            if (isIndexedElement && IsVectorType(resolvedType, out string vecElem))
            {
                resolvedType = vecElem;
            }

            // 3. Vector methods (supports vec<T> and vec<T>* with auto-deref)
            if (!isIndexedElement &&
                (IsVectorType(resolvedType, out _) ||
                 targetObj.EndsWith("arr", StringComparison.OrdinalIgnoreCase) ||
                 targetObj.EndsWith("list", StringComparison.OrdinalIgnoreCase) ||
                 targetObj.EndsWith("items", StringComparison.OrdinalIgnoreCase) ||
                 targetObj.EndsWith("tokens", StringComparison.OrdinalIgnoreCase)))
            {
                int idx = 0;
                foreach (var vm in GrassLanguageData.VecMethods)
                {
                    var item = new CompletionItem(
                        displayText: vm.Name,
                        source: this,
                        icon: FunctionIcon,
                        filters: ImmutableArray<CompletionFilter>.Empty,
                        suffix: "()",
                        insertText: vm.Name,
                        sortText: $"0{idx}_{vm.Name}",
                        filterText: vm.Name,
                        attributeIcons: ImmutableArray<ImageElement>.Empty);
                    item.Properties.AddProperty("GrassDescription", $"{vm.Signature}\n{vm.Documentation}");
                    builder.Add(item);
                    idx++;
                }
                return;
            }

            // 4. Class / Struct members (local, project, and stdlib)
            GrassSymbol currentClass = FindEnclosingStruct(parseResult, caretPos);
            GrassSymbol structDef = null;
            bool allowPrivate = false;

            if (targetObj.Equals("this", StringComparison.Ordinal))
            {
                structDef = currentClass;
                allowPrivate = true;
            }
            else
            {
                if (!string.IsNullOrEmpty(resolvedType))
                {
                    structDef = FindStructDefinition(resolvedType, parseResult, workspaceIndex);
                }
                if (structDef == null)
                {
                    structDef = FindStructDefinition(targetObj, parseResult, workspaceIndex);
                }
                if (structDef != null && currentClass != null && string.Equals(structDef.Name, currentClass.Name, StringComparison.Ordinal))
                {
                    allowPrivate = true;
                }
            }

            if (structDef != null)
            {
                var seenMembers = new HashSet<string>(StringComparer.Ordinal);
                foreach (var f in structDef.Fields)
                {
                    if (!f.IsPublic && !allowPrivate) continue;
                    if (!seenMembers.Add(f.Name)) continue;

                    var item = new CompletionItem(
                        displayText: f.Name,
                        source: this,
                        icon: FieldIcon,
                        filters: ImmutableArray<CompletionFilter>.Empty,
                        suffix: $" : {f.TypeName}",
                        insertText: f.Name,
                        sortText: "00_" + f.Name,
                        filterText: f.Name,
                        attributeIcons: ImmutableArray<ImageElement>.Empty);
                    item.Properties.AddProperty("GrassDescription", $"Поле {structDef.Name}: {f.TypeName} {f.Name}");
                    builder.Add(item);
                }

                foreach (var m in structDef.Methods)
                {
                    if (!m.IsPublic && !allowPrivate) continue;
                    if (m.Name == structDef.Name) continue; // skip constructor
                    if (!seenMembers.Add(m.Name)) continue;

                    string p = string.Join(", ", m.Parameters);
                    var item = new CompletionItem(
                        displayText: m.Name,
                        source: this,
                        icon: FunctionIcon,
                        filters: ImmutableArray<CompletionFilter>.Empty,
                        suffix: $"({p}) : {m.ReturnType}",
                        insertText: m.Name,
                        sortText: "01_" + m.Name,
                        filterText: m.Name,
                        attributeIcons: ImmutableArray<ImageElement>.Empty);
                    item.Properties.AddProperty("GrassDescription", $"Метод {structDef.Name}: {m.GetSignature()}");
                    builder.Add(item);
                }
            }
        }

        private void AddSymbolItem(ImmutableArray<CompletionItem>.Builder builder, GrassSymbol sym, string sortText, ImageElement icon, string suffix)
        {
            var item = new CompletionItem(
                displayText: sym.Name,
                source: this,
                icon: icon,
                filters: ImmutableArray<CompletionFilter>.Empty,
                suffix: $" {suffix} : {sym.TypeName}",
                insertText: sym.Name,
                sortText: sortText,
                filterText: sym.Name,
                attributeIcons: ImmutableArray<ImageElement>.Empty);
            item.Properties.AddProperty("GrassDescription", sym.GetDescription());
            builder.Add(item);
        }

        private static bool IsInsideStringOrComment(SnapshotPoint point)
        {
            ITextSnapshotLine line = point.GetContainingLine();
            string lineText = line.GetText();
            int col = point.Position - line.Start.Position;
            if (col > lineText.Length) col = lineText.Length;

            int commentIdx = lineText.IndexOf("//", StringComparison.Ordinal);
            if (commentIdx >= 0 && commentIdx < col)
            {
                bool inQuotesBefore = false;
                for (int i = 0; i < commentIdx; i++)
                {
                    if (lineText[i] == '"' && (i == 0 || lineText[i - 1] != '\\'))
                        inQuotesBefore = !inQuotesBefore;
                }
                if (!inQuotesBefore) return true;
            }

            bool insideQuote = false;
            for (int i = 0; i < col; i++)
            {
                if (lineText[i] == '"' && (i == 0 || lineText[i - 1] != '\\'))
                {
                    insideQuote = !insideQuote;
                }
            }
            return insideQuote;
        }

        private SnapshotSpan FindApplicableSpan(SnapshotPoint point)
        {
            ITextSnapshot snapshot = point.Snapshot;
            int pos = point.Position;

            if (pos > 0 && snapshot[pos - 1] == '.')
                return new SnapshotSpan(snapshot, pos, 0);

            if (pos >= 2 && snapshot[pos - 1] == ':' && snapshot[pos - 2] == ':')
                return new SnapshotSpan(snapshot, pos, 0);

            int start = pos;
            while (start > 0)
            {
                char ch = snapshot[start - 1];
                if (char.IsLetterOrDigit(ch) || ch == '_' || ch == '!' || ch == '-')
                    start--;
                else
                    break;
            }

            int end = pos;
            while (end < snapshot.Length)
            {
                char ch = snapshot[end];
                if (char.IsLetterOrDigit(ch) || ch == '_' || ch == '!' || ch == '-')
                    end++;
                else
                    break;
            }

            return new SnapshotSpan(snapshot, Span.FromBounds(start, end));
        }
    }
}
