using System;
using System.ComponentModel.Composition;
using Microsoft.VisualStudio.Text;
using Microsoft.VisualStudio.Text.BraceCompletion;
using Microsoft.VisualStudio.Text.Editor;
using Microsoft.VisualStudio.Text.Editor.OptionsExtensionMethods;
using Microsoft.VisualStudio.Utilities;

namespace GrassGreen.VisualStudio.BraceCompletion
{
    [Export(typeof(IBraceCompletionContextProvider))]
    [BracePair('{', '}')]
    [BracePair('(', ')')]
    [BracePair('[', ']')]
    [BracePair('"', '"')]
    [ContentType("GrassGreen")]
    public sealed class GrassBraceCompletionProvider : IBraceCompletionContextProvider
    {
        public bool TryCreateContext(
            ITextView textView,
            SnapshotPoint openingPoint,
            char openingBrace,
            char closingBrace,
            out IBraceCompletionContext context)
        {
            context = null;
            if (textView == null || textView.TextBuffer == null)
                return false;

            if (IsInsideStringOrComment(openingPoint, openingBrace))
                return false;

            context = new GrassBraceCompletionContext();
            return true;
        }

        private static bool IsInsideStringOrComment(SnapshotPoint openingPoint, char openingBrace)
        {
            ITextSnapshot snapshot = openingPoint.Snapshot;
            int pos = openingPoint.Position;
            if (pos <= 0) return false;

            ITextSnapshotLine line = openingPoint.GetContainingLine();
            string lineText = line.GetText();
            int col = pos - line.Start.Position;
            if (col > lineText.Length) col = lineText.Length;

            bool inDoubleQuote = false;
            bool inSingleQuote = false;

            for (int i = 0; i < col; i++)
            {
                char ch = lineText[i];
                if (ch == '\\')
                {
                    i++;
                    continue;
                }

                if (!inSingleQuote && ch == '"')
                {
                    inDoubleQuote = !inDoubleQuote;
                    continue;
                }

                if (!inDoubleQuote && ch == '\'')
                {
                    inSingleQuote = !inSingleQuote;
                    continue;
                }

                if (!inDoubleQuote && !inSingleQuote && ch == '/' && i + 1 < col && lineText[i + 1] == '/')
                {
                    return true;
                }
            }

            if (inDoubleQuote || inSingleQuote)
                return true;

            // Check multi-line block comments up to openingPoint
            string prefix = snapshot.GetText(0, pos);
            int lastOpenBlock = prefix.LastIndexOf("/*", StringComparison.Ordinal);
            if (lastOpenBlock >= 0)
            {
                int lastCloseBlock = prefix.LastIndexOf("*/", StringComparison.Ordinal);
                if (lastCloseBlock < lastOpenBlock)
                    return true;
            }

            return false;
        }
    }

    internal sealed class GrassBraceCompletionContext : IBraceCompletionContext
    {
        public void Start(IBraceCompletionSession session)
        {
        }

        public void Finish(IBraceCompletionSession session)
        {
        }

        public bool AllowOverType(IBraceCompletionSession session)
        {
            return true;
        }

        public void OnReturn(IBraceCompletionSession session)
        {
            if (session == null || session.OpeningBrace != '{' || session.ClosingBrace != '}')
                return;

            ITextBuffer buffer = session.SubjectBuffer;
            ITextSnapshot snapshot = buffer.CurrentSnapshot;

            SnapshotPoint opening = session.OpeningPoint.GetPoint(snapshot);
            SnapshotPoint closing = session.ClosingPoint.GetPoint(snapshot);

            int bodyStart = opening.Position + 1;
            int bodyEnd = closing.Position - 1;
            if (bodyStart < 0 || bodyEnd < bodyStart || bodyEnd > snapshot.Length)
                return;

            string between = snapshot.GetText(bodyStart, bodyEnd - bodyStart);
            for (int i = 0; i < between.Length; i++)
            {
                if (!char.IsWhiteSpace(between[i]))
                    return;
            }

            ITextSnapshotLine openLine = opening.GetContainingLine();
            string openLineText = openLine.GetText();
            int baseIndentLen = 0;
            while (baseIndentLen < openLineText.Length && (openLineText[baseIndentLen] == ' ' || openLineText[baseIndentLen] == '\t'))
            {
                baseIndentLen++;
            }
            string baseIndent = openLineText.Substring(0, baseIndentLen);

            bool convertTabsToSpaces = true;
            int indentSize = 4;
            try
            {
                var options = session.TextView?.Options;
                if (options != null)
                {
                    convertTabsToSpaces = options.IsConvertTabsToSpacesEnabled();
                    indentSize = options.GetIndentSize();
                }
            }
            catch
            {
                convertTabsToSpaces = true;
                indentSize = 4;
            }

            if (indentSize <= 0) indentSize = 4;
            string indentUnit = convertTabsToSpaces ? new string(' ', indentSize) : "\t";
            string innerIndent = baseIndent + indentUnit;

            string newline = openLine.GetLineBreakText();
            if (string.IsNullOrEmpty(newline))
                newline = Environment.NewLine;

            string formattedBlock = newline + innerIndent + newline + baseIndent;

            ITextSnapshot afterSnapshot;
            using (var edit = buffer.CreateEdit())
            {
                edit.Replace(Span.FromBounds(bodyStart, bodyEnd), formattedBlock);
                afterSnapshot = edit.Apply();
            }

            if (afterSnapshot != null && session.TextView != null)
            {
                int caretPos = Math.Min(bodyStart + newline.Length + innerIndent.Length, afterSnapshot.Length);
                session.TextView.Caret.MoveTo(new SnapshotPoint(afterSnapshot, caretPos));
                session.TextView.Caret.EnsureVisible();
            }
        }
    }
}
