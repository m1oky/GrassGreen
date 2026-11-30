using System;
using System.Collections.Generic;
using System.Text;
using GrassGreen.VisualStudio.Constants;

namespace GrassGreen.VisualStudio.Parser
{
    public class GrassParser
    {
        private readonly List<GrassToken> _tokens;
        private readonly int _count;
        private readonly string _sourceFilePath;
        private int _index;

        private readonly List<GrassSymbol> _symbols;
        private readonly List<GrassSyntaxError> _errors;
        private readonly HashSet<string> _includedModules;

        private string _currentScope = "global";
        private int _braceDepth = 0;

        public GrassParser(List<GrassToken> tokens, string sourceFilePath = null)
        {
            _tokens = tokens ?? new List<GrassToken>();
            _count = _tokens.Count;
            _sourceFilePath = sourceFilePath;
            _index = 0;

            _symbols = new List<GrassSymbol>();
            _errors = new List<GrassSyntaxError>();
            _includedModules = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        }

        private GrassToken Peek(int offset = 0)
        {
            int i = _index + offset;
            if (i >= _count)
                return _count > 0 ? _tokens[_count - 1] : default(GrassToken);
            return _tokens[i];
        }

        private GrassToken Advance()
        {
            GrassToken tok = Peek();
            if (_index < _count) _index++;
            return tok;
        }

        private bool Match(string text)
        {
            if (Peek().Text == text)
            {
                Advance();
                return true;
            }
            return false;
        }

        private void SkipTrivia()
        {
            while (Peek().Kind == GrassTokenKind.CommentLine || Peek().Kind == GrassTokenKind.CommentBlock)
            {
                Advance();
            }
        }

        public GrassParseResult Parse()
        {
            // 1. First pass: Lexical error verification and bracket balance check
            CheckLexicalAndBrackets();

            // 2. Second pass: Parse declarations and extract AST symbols (classes, structs, enums, functions, variables)
            _index = 0;
            _braceDepth = 0;
            _currentScope = "global";

            while (_index < _count)
            {
                GrassToken tok = Peek();
                if (tok.Kind == GrassTokenKind.EndOfFile) break;

                // Directives (!GrassGreen!, !Lexer!, !Token!, !Math!, etc.)
                if (tok.Kind == GrassTokenKind.Directive)
                {
                    Advance();
                    if (!GrassLanguageData.IsDirectiveValid(tok.Text, _sourceFilePath))
                    {
                        _errors.Add(new GrassSyntaxError(
                            $"Модуль '{tok.Text}' не найден ни в папке проекта, ни в C:\\GrassGreen\\stdlib.",
                            tok.Start, tok.Length, tok.Line, tok.Column));
                    }
                    else
                    {
                        _includedModules.Add(tok.Text);
                    }
                    continue;
                }

                // Skip comments
                if (tok.Kind == GrassTokenKind.CommentLine || tok.Kind == GrassTokenKind.CommentBlock)
                {
                    Advance();
                    continue;
                }

                // 'use utf' directive
                if (tok.Text == "use")
                {
                    ParseUseDirective();
                    continue;
                }

                // Enum declaration: enum Name { ... }
                if (tok.Text == "enum" && Peek(1).Kind == GrassTokenKind.Identifier)
                {
                    ParseEnumDeclaration();
                    continue;
                }

                // Class / Struct declaration: [public|private|final] class Name ... { ... } or struct Name { ... }
                if ((tok.Text == "final" || tok.Text == "public" || tok.Text == "private" || tok.Text == "abstract") &&
                    (Peek(1).Text == "class" || Peek(1).Text == "struct"))
                {
                    Advance();
                    ParseStructOrClassDeclaration();
                    continue;
                }
                if ((tok.Text == "class" || tok.Text == "struct") && Peek(1).Kind == GrassTokenKind.Identifier)
                {
                    ParseStructOrClassDeclaration();
                    continue;
                }

                // Namespace pass-through
                if (tok.Text == "namespace" && Peek(1).Kind == GrassTokenKind.Identifier)
                {
                    Advance();
                    Advance();
                    continue;
                }

                // Function declaration: e.g. int main(), vec<Token> tokenize(), void run()
                if (TryPeekTypeFollowedByMember(out int afterTypeIdx) &&
                    afterTypeIdx < _count &&
                    IsNameToken(_tokens[afterTypeIdx]) &&
                    afterTypeIdx + 1 < _count &&
                    _tokens[afterTypeIdx + 1].Text == "(")
                {
                    ParseFunctionDeclaration();
                    continue;
                }

                // Variable declaration: int x = ..., vec<Token>* tokPtr = ..., take x = ...
                if (IsVariableDeclarationStart())
                {
                    ParseVariableDeclaration();
                    continue;
                }

                // Imports
                if (tok.Text == "import" || tok.Text == "include")
                {
                    Advance();
                    if (Peek().Kind != GrassTokenKind.String)
                    {
                        _errors.Add(new GrassSyntaxError(
                            "Ожидалась строка с путем к файлу после 'import': import \"module.grass\";",
                            Peek().Start, Peek().Length, Peek().Line, Peek().Column));
                    }
                    else
                    {
                        Advance();
                    }
                    if (Peek().Text == ";") Advance();
                    continue;
                }

                // Scope tracking for blocks
                if (tok.Text == "{")
                {
                    _braceDepth++;
                    Advance();
                    continue;
                }
                if (tok.Text == "}")
                {
                    _braceDepth--;
                    if (_braceDepth <= 0)
                    {
                        _braceDepth = 0;
                        _currentScope = "global";
                    }
                    Advance();
                    continue;
                }

                Advance();
            }

            return new GrassParseResult(_tokens, _symbols, _errors, _includedModules);
        }

        private void CheckLexicalAndBrackets()
        {
            var bracketStack = new Stack<GrassToken>();

            foreach (var tok in _tokens)
            {
                if (tok.IsUnterminated)
                {
                    if (tok.Kind == GrassTokenKind.String)
                        _errors.Add(new GrassSyntaxError("Незакрытая строковая константа (ожидается '\"')", tok.Start, tok.Length, tok.Line, tok.Column));
                    else if (tok.Kind == GrassTokenKind.CommentBlock)
                        _errors.Add(new GrassSyntaxError("Незакрытый блочный комментарий (ожидается '*/')", tok.Start, tok.Length, tok.Line, tok.Column));
                    else if (tok.Kind == GrassTokenKind.Directive)
                        _errors.Add(new GrassSyntaxError("Незакрытая директива модуля (ожидается закрывающий '!')", tok.Start, tok.Length, tok.Line, tok.Column));
                    else if (tok.Kind == GrassTokenKind.Number)
                        _errors.Add(new GrassSyntaxError("Некорректная числовая константа", tok.Start, tok.Length, tok.Line, tok.Column));
                }

                if (tok.Text == "{" || tok.Text == "(" || tok.Text == "[")
                {
                    bracketStack.Push(tok);
                }
                else if (tok.Text == "}" || tok.Text == ")" || tok.Text == "]")
                {
                    if (bracketStack.Count == 0)
                    {
                        _errors.Add(new GrassSyntaxError($"Лишняя закрывающая скобка '{tok.Text}'", tok.Start, tok.Length, tok.Line, tok.Column));
                    }
                    else
                    {
                        var openTok = bracketStack.Pop();
                        if (!AreMatchingBrackets(openTok.Text, tok.Text))
                        {
                            _errors.Add(new GrassSyntaxError(
                                $"Несоответствующая закрывающая скобка '{tok.Text}', ожидалась парная для '{openTok.Text}' со строки {openTok.Line}",
                                tok.Start, tok.Length, tok.Line, tok.Column));
                        }
                    }
                }
            }

            while (bracketStack.Count > 0)
            {
                var unclosed = bracketStack.Pop();
                _errors.Add(new GrassSyntaxError($"Незакрытая скобка '{unclosed.Text}'", unclosed.Start, unclosed.Length, unclosed.Line, unclosed.Column));
            }
        }

        private static bool AreMatchingBrackets(string open, string close)
        {
            return (open == "{" && close == "}") ||
                   (open == "(" && close == ")") ||
                   (open == "[" && close == "]");
        }

        private static bool IsNameToken(GrassToken tok)
        {
            return tok.Kind == GrassTokenKind.Identifier || tok.Kind == GrassTokenKind.BuiltinFunction;
        }

        private static bool IsTypeKeyword(string text)
        {
            if (string.IsNullOrEmpty(text)) return false;
            return text == "take" || text == "fn" || text == "fun" || text == "func" ||
                   GrassLanguageData.Types.Contains(text);
        }

        private bool IsTypeStartToken(GrassToken tok)
        {
            if (tok.Kind == GrassTokenKind.EndOfFile) return false;
            if (IsTypeKeyword(tok.Text)) return true;
            if (tok.Kind == GrassTokenKind.Identifier)
            {
                if (tok.Text == "return" || tok.Text == "if" || tok.Text == "else" ||
                    tok.Text == "while" || tok.Text == "for" || tok.Text == "break" ||
                    tok.Text == "continue" || tok.Text == "new" || tok.Text == "delete" ||
                    tok.Text == "true" || tok.Text == "false" || tok.Text == "null" ||
                    tok.Text == "nullptr" || tok.Text == "this" || tok.Text == "gout" ||
                    tok.Text == "gin")
                {
                    return false;
                }
                return true;
            }
            return false;
        }

        private bool TryPeekTypeFollowedByMember(out int afterTypeIndex)
        {
            return TryScanTypeSpan(_index, out afterTypeIndex, out _);
        }

        private bool TryScanTypeSpan(int startIndex, out int nextIndex, out string typeName)
        {
            nextIndex = startIndex;
            typeName = null;
            int idx = startIndex;

            while (idx < _count &&
                   (_tokens[idx].Text == "volatile" || _tokens[idx].Text == "static" || _tokens[idx].Text == "const"))
            {
                idx++;
            }

            if (idx >= _count) return false;
            GrassToken baseTok = _tokens[idx];
            if (!IsTypeStartToken(baseTok)) return false;

            var sb = new StringBuilder(baseTok.Text);
            idx++;

            // Handle Namespace::Type
            while (idx + 1 < _count && _tokens[idx].Text == "::" && _tokens[idx + 1].Kind == GrassTokenKind.Identifier)
            {
                sb.Append("::");
                sb.Append(_tokens[idx + 1].Text);
                idx += 2;
            }

            // Handle generic template arguments like vec<Token> or vec<int>
            if (idx < _count && _tokens[idx].Text == "<")
            {
                int depth = 0;
                int scan = idx;
                var genSb = new StringBuilder();
                bool closed = false;
                while (scan < _count)
                {
                    string t = _tokens[scan].Text;
                    genSb.Append(t);
                    if (t == "<") depth++;
                    else if (t == ">")
                    {
                        depth--;
                        if (depth == 0)
                        {
                            scan++;
                            closed = true;
                            break;
                        }
                    }
                    else if (t == ">>")
                    {
                        depth -= 2;
                        if (depth <= 0)
                        {
                            scan++;
                            closed = true;
                            break;
                        }
                    }
                    else if (t == ";" || t == "{" || t == "}" || t == "(" || t == ")" || _tokens[scan].Kind == GrassTokenKind.EndOfFile)
                    {
                        break;
                    }
                    scan++;
                }
                if (closed)
                {
                    sb.Append(genSb.ToString());
                    idx = scan;
                }
            }

            // Handle pointer suffix(es) '*', '**'
            while (idx < _count && _tokens[idx].Text == "*")
            {
                sb.Append('*');
                idx++;
            }

            typeName = sb.ToString();
            nextIndex = idx;
            return true;
        }

        private string ReadTypeName(out GrassToken firstTok)
        {
            while (Peek().Text == "volatile" || Peek().Text == "static" || Peek().Text == "const" || Peek().Text == "final")
            {
                Advance();
            }

            firstTok = Peek();
            if (TryScanTypeSpan(_index, out int nextIdx, out string typeName))
            {
                _index = nextIdx;
                return typeName;
            }

            return Advance().Text;
        }

        private void ParseEnumDeclaration()
        {
            Advance(); // 'enum'
            if (Peek().Kind != GrassTokenKind.Identifier) return;
            GrassToken nameTok = Advance();

            var enumSym = new GrassSymbol(
                nameTok.Text,
                GrassSymbolKind.Enum,
                "enum",
                nameTok.Line,
                nameTok.Column,
                nameTok.Start,
                nameTok.Length,
                "global");

            if (Peek().Text == "{")
            {
                enumSym.BodyStart = Peek().Start;
                Advance(); // '{'
                while (Peek().Text != "}" && Peek().Kind != GrassTokenKind.EndOfFile)
                {
                    SkipTrivia();
                    if (Peek().Text == "}" || Peek().Kind == GrassTokenKind.EndOfFile) break;

                    if (Peek().Kind == GrassTokenKind.Identifier)
                    {
                        GrassToken valTok = Advance();
                        enumSym.EnumValues.Add(valTok.Text);
                        while (Peek().Text != "," && Peek().Text != ";" && Peek().Text != "}" && Peek().Kind != GrassTokenKind.EndOfFile)
                        {
                            Advance();
                        }
                    }
                    else
                    {
                        Advance();
                    }

                    if (Peek().Text == "," || Peek().Text == ";")
                    {
                        Advance();
                    }
                }
                if (Peek().Text == "}")
                {
                    enumSym.BodyEnd = Peek().Start + Peek().Length;
                    Advance();
                }
            }

            _symbols.Add(enumSym);
        }

        private void ParseFunctionDeclaration()
        {
            string retType = ReadTypeName(out _);
            if (!IsNameToken(Peek())) return;

            GrassToken nameTok = Advance();
            if (Peek().Text != "(") return;
            Advance(); // '('

            var funcSymbol = new GrassSymbol(
                nameTok.Text,
                GrassSymbolKind.Function,
                retType,
                nameTok.Line,
                nameTok.Column,
                nameTok.Start,
                nameTok.Length,
                "global");

            _currentScope = nameTok.Text;
            ParseParameterList(funcSymbol.Parameters, _currentScope);

            if (Peek().Text == ")")
            {
                Advance();
            }

            SkipTrivia();
            if (Peek().Text == "{")
            {
                funcSymbol.BodyStart = Peek().Start;
                int depth = 0;
                for (int i = _index; i < _count; i++)
                {
                    if (_tokens[i].Text == "{") depth++;
                    else if (_tokens[i].Text == "}")
                    {
                        depth--;
                        if (depth == 0)
                        {
                            funcSymbol.BodyEnd = _tokens[i].Start + _tokens[i].Length;
                            break;
                        }
                    }
                }
            }

            _symbols.Add(funcSymbol);
        }

        private void ParseParameterList(List<string> parameterSignatures, string scopeName, bool addSymbols = true)
        {
            while (Peek().Text != ")" && Peek().Kind != GrassTokenKind.EndOfFile)
            {
                SkipTrivia();
                if (Peek().Text == ")" || Peek().Kind == GrassTokenKind.EndOfFile) break;
                if (Peek().Text == ",")
                {
                    Advance();
                    continue;
                }

                string paramType = "take";
                if (TryScanTypeSpan(_index, out int afterTypeIdx, out string scannedType) &&
                    afterTypeIdx < _count &&
                    IsNameToken(_tokens[afterTypeIdx]))
                {
                    paramType = scannedType;
                    _index = afterTypeIdx;
                }

                if (IsNameToken(Peek()))
                {
                    GrassToken paramTok = Advance();
                    parameterSignatures.Add($"{paramType} {paramTok.Text}");

                    if (addSymbols)
                    {
                        var paramSymbol = new GrassSymbol(
                            paramTok.Text,
                            GrassSymbolKind.Parameter,
                            paramType,
                            paramTok.Line,
                            paramTok.Column,
                            paramTok.Start,
                            paramTok.Length,
                            scopeName);
                        _symbols.Add(paramSymbol);
                    }

                    // Skip optional default parameter value (= ...)
                    if (Peek().Text == "=")
                    {
                        while (Peek().Text != "," && Peek().Text != ")" && Peek().Kind != GrassTokenKind.EndOfFile)
                        {
                            Advance();
                        }
                    }
                }
                else
                {
                    Advance();
                }
            }
        }

        private void ParseStructOrClassDeclaration()
        {
            string declKind = Advance().Text; // 'class' or 'struct'
            if (Peek().Kind != GrassTokenKind.Identifier) return;
            GrassToken nameTok = Advance();

            var structSym = new GrassSymbol(
                nameTok.Text,
                GrassSymbolKind.Struct,
                declKind,
                nameTok.Line,
                nameTok.Column,
                nameTok.Start,
                nameTok.Length,
                "global");

            // Skip optional inheritance clause: extends BaseClass / implements Iface
            while (Peek().Text != "{" && Peek().Text != ";" && Peek().Kind != GrassTokenKind.EndOfFile)
            {
                Advance();
            }

            if (Peek().Text == "{")
            {
                structSym.BodyStart = Peek().Start;
                Advance(); // '{'
                while (Peek().Text != "}" && Peek().Kind != GrassTokenKind.EndOfFile)
                {
                    SkipTrivia();
                    if (Peek().Text == "}" || Peek().Kind == GrassTokenKind.EndOfFile) break;

                    if (Peek().Text == "," || Peek().Text == ";")
                    {
                        Advance();
                        continue;
                    }

                    bool isPublic = (declKind == "struct");
                    bool isStatic = false;
                    while (Peek().Text == "public" || Peek().Text == "private" || Peek().Text == "protected" ||
                           Peek().Text == "static" || Peek().Text == "final" || Peek().Text == "virtual" ||
                           Peek().Text == "override" || Peek().Text == "const")
                    {
                        string mod = Advance().Text;
                        if (mod == "public") isPublic = true;
                        else if (mod == "private" || mod == "protected") isPublic = false;
                        else if (mod == "static") isStatic = true;

                        if (Peek().Text == ":") Advance(); // public: style
                    }

                    SkipTrivia();
                    if (Peek().Text == "}" || Peek().Kind == GrassTokenKind.EndOfFile) break;

                    // Destructor: ~ClassName() { ... }
                    if (Peek().Text == "~" && Peek(1).Kind == GrassTokenKind.Identifier)
                    {
                        Advance(); // ~
                        Advance(); // ClassName
                        SkipBalancedParensAndBody();
                        continue;
                    }

                    // Constructor or method without return type: ClassName(...) { ... } or method(...) { ... }
                    if (IsNameToken(Peek()) && Peek(1).Text == "(")
                    {
                        GrassToken methNameTok = Advance();
                        Advance(); // '('
                        var meth = new GrassStructMethod(methNameTok.Text, methNameTok.Text == nameTok.Text ? nameTok.Text : "take", methNameTok.Line, isPublic, isStatic);
                        ParseParameterList(meth.Parameters, structSym.Name, addSymbols: false);
                        if (Peek().Text == ")") Advance();
                        SkipTrivia();
                        if (Peek().Text == "{")
                        {
                            ConsumeBlockSpan(out int bStart, out int bEnd);
                            meth.BodyStart = bStart;
                            meth.BodyEnd = bEnd;
                        }
                        structSym.Methods.Add(meth);
                        AddMethodSymbol(structSym.Name, meth, methNameTok);
                        continue;
                    }

                    // Method with explicit return type (including int, string, vec<Token>, etc.)
                    if (TryScanTypeSpan(_index, out int afterRetIdx, out string retType) &&
                        afterRetIdx < _count &&
                        IsNameToken(_tokens[afterRetIdx]) &&
                        afterRetIdx + 1 < _count &&
                        _tokens[afterRetIdx + 1].Text == "(")
                    {
                        _index = afterRetIdx;
                        GrassToken methNameTok = Advance();
                        Advance(); // '('
                        var meth = new GrassStructMethod(methNameTok.Text, retType, methNameTok.Line, isPublic, isStatic);
                        ParseParameterList(meth.Parameters, structSym.Name, addSymbols: false);
                        if (Peek().Text == ")") Advance();
                        SkipTrivia();
                        if (Peek().Text == "{")
                        {
                            ConsumeBlockSpan(out int bStart, out int bEnd);
                            meth.BodyStart = bStart;
                            meth.BodyEnd = bEnd;
                        }
                        structSym.Methods.Add(meth);
                        AddMethodSymbol(structSym.Name, meth, methNameTok);
                        continue;
                    }

                    // Field declaration: e.g. private string input; private Expression* a, b; private Expression *a, *b;
                    if (TryScanTypeSpan(_index, out int afterFieldTypeIdx, out string fieldType) &&
                        afterFieldTypeIdx < _count &&
                        Peek().Text != "take" &&
                        IsNameToken(_tokens[afterFieldTypeIdx]))
                    {
                        _index = afterFieldTypeIdx;
                        string baseFieldType = fieldType.TrimEnd('*');
                        while (true)
                        {
                            string itemType = fieldType;
                            if (Peek().Text == "*")
                            {
                                itemType = baseFieldType;
                                while (Peek().Text == "*")
                                {
                                    Advance();
                                    itemType += "*";
                                }
                            }
                            if (!IsNameToken(Peek())) break;
                            GrassToken fieldNameTok = Advance();
                            if (Peek().Text == "=")
                            {
                                while (Peek().Text != ";" && Peek().Text != "," && Peek().Text != "}" && Peek().Kind != GrassTokenKind.EndOfFile)
                                {
                                    Advance();
                                }
                            }
                            structSym.Fields.Add(new GrassStructField(fieldNameTok.Text, itemType, isPublic, isStatic));
                            if (Peek().Text != ",") break;
                            Advance(); // ','
                        }
                    }
                    else if (Peek().Text == "take" || Peek().Text == "var" || Peek().Text == "let")
                    {
                        Advance();
                        if (IsNameToken(Peek()))
                        {
                            GrassToken fieldName = Advance();
                            if (Peek().Text == "=")
                            {
                                while (Peek().Text != ";" && Peek().Text != "," && Peek().Text != "}" && Peek().Kind != GrassTokenKind.EndOfFile)
                                {
                                    Advance();
                                }
                            }
                            structSym.Fields.Add(new GrassStructField(fieldName.Text, "take", isPublic, isStatic));
                        }
                    }
                    else if (Peek().Kind == GrassTokenKind.Identifier && (Peek(1).Text == ":" || Peek(1).Text == "="))
                    {
                        GrassToken first = Advance();
                        Advance(); // ':' or '='
                        string fType = "take";
                        if (TryScanTypeSpan(_index, out int afterFt, out string parsedFt))
                        {
                            fType = parsedFt;
                            _index = afterFt;
                        }
                        structSym.Fields.Add(new GrassStructField(first.Text, fType, isPublic, isStatic));
                    }
                    else
                    {
                        Advance();
                    }

                    if (Peek().Text == "," || Peek().Text == ";")
                    {
                        Advance();
                    }
                }
                if (Peek().Text == "}")
                {
                    structSym.BodyEnd = Peek().Start + Peek().Length;
                    Advance();
                }
            }

            _symbols.Add(structSym);
        }

        private void AddMethodSymbol(string ownerName, GrassStructMethod meth, GrassToken methNameTok)
        {
            var methSymbol = new GrassSymbol(
                meth.Name,
                GrassSymbolKind.Function,
                meth.ReturnType,
                meth.Line,
                methNameTok.Column,
                methNameTok.Start,
                methNameTok.Length,
                ownerName);
            methSymbol.Parameters.AddRange(meth.Parameters);
            methSymbol.BodyStart = meth.BodyStart;
            methSymbol.BodyEnd = meth.BodyEnd;
            _symbols.Add(methSymbol);
        }

        private void ConsumeBlockSpan(out int bodyStart, out int bodyEnd)
        {
            bodyStart = Peek().Start;
            bodyEnd = bodyStart;
            Advance(); // '{'
            int depth = 1;
            while (depth > 0 && Peek().Kind != GrassTokenKind.EndOfFile)
            {
                if (Peek().Text == "{") depth++;
                else if (Peek().Text == "}")
                {
                    depth--;
                    if (depth == 0)
                    {
                        bodyEnd = Peek().Start + Peek().Length;
                        Advance(); // '}'
                        break;
                    }
                }
                Advance();
            }
        }

        private void SkipBalancedParensAndBody()
        {
            if (Peek().Text == "(")
            {
                int p = 0;
                do
                {
                    if (Peek().Text == "(") p++;
                    else if (Peek().Text == ")") p--;
                    Advance();
                } while (p > 0 && Peek().Kind != GrassTokenKind.EndOfFile);
            }
            SkipTrivia();
            if (Peek().Text == "{")
            {
                ConsumeBlockSpan(out _, out _);
            }
        }

        private bool IsVariableDeclarationStart()
        {
            GrassToken t0 = Peek();
            if (t0.Text == "volatile" || t0.Text == "static" || t0.Text == "const" || t0.Text == "final")
            {
                t0 = Peek(1);
            }

            if (t0.Text == "take" || t0.Text == "set" || t0.Text == "var" || t0.Text == "let" ||
                IsTypeKeyword(t0.Text))
            {
                if (t0.Text == "void")
                    return TryScanTypeSpan(_index, out int afterVoid, out string scanned) && scanned.Contains("*") && afterVoid < _count && IsNameToken(_tokens[afterVoid]);

                return TryScanTypeSpan(_index, out int afterType, out _) && afterType < _count && IsNameToken(_tokens[afterType]);
            }

            // Custom class/struct/enum variable declaration: Scanner sc = ...; or Token t;
            if (t0.Kind == GrassTokenKind.Identifier &&
                TryScanTypeSpan(_index, out int afterCustomIdx, out _) &&
                afterCustomIdx < _count &&
                IsNameToken(_tokens[afterCustomIdx]))
            {
                bool isKnownType = _symbols.Exists(s => (s.Kind == GrassSymbolKind.Struct || s.Kind == GrassSymbolKind.Enum) && s.Name == t0.Text);
                if (isKnownType) return true;

                // Heuristic for cross-file class/enum types: PascalCase TypeName followed by identifier varName and ';' or '=' or ','
                if (char.IsUpper(t0.Text[0]) && afterCustomIdx + 1 < _count)
                {
                    string afterName = _tokens[afterCustomIdx + 1].Text;
                    if (afterName == "=" || afterName == ";" || afterName == ",")
                        return true;
                }
            }

            return false;
        }

        private void ParseVariableDeclaration()
        {
            int savedIndex = _index;
            string declType = ReadTypeName(out GrassToken declTok);

            // Handle invalid 'take' syntax: e.g. take = 5; or take 123;
            if (declType == "take")
            {
                GrassToken next = Peek();
                if (next.Text == "=" || next.Kind == GrassTokenKind.Number || (next.Kind != GrassTokenKind.Identifier && next.Text != ";"))
                {
                    _errors.Add(new GrassSyntaxError(
                        "Некорректный синтаксис 'take': ожидается имя переменной или функции (например: 'take x = 10;')",
                        next.Start, next.Length, next.Line, next.Column));
                    return;
                }
                if (next.Text == ";")
                {
                    _errors.Add(new GrassSyntaxError(
                        "Ожидалось имя переменной после ключевого слова 'take'",
                        declTok.Start, declTok.Length, declTok.Line, declTok.Column));
                    return;
                }
            }

            // Parse variable names (e.g. int a = 1, b = 2; or vec<Token>* tokPtr = &tokens;)
            if (!IsNameToken(Peek()))
            {
                _index = savedIndex + 1;
                return;
            }

            string baseDeclType = declType.TrimEnd('*');
            while (Peek().Text == "*" || IsNameToken(Peek()))
            {
                string itemType = declType;
                if (Peek().Text == "*")
                {
                    itemType = baseDeclType;
                    while (Peek().Text == "*")
                    {
                        Advance();
                        itemType += "*";
                    }
                }
                if (!IsNameToken(Peek())) break;
                GrassToken varTok = Advance();
                string inferredType = itemType;
                bool hasInitializer = false;

                if (Peek().Text == "=")
                {
                    hasInitializer = true;
                    Advance(); // '='
                    GrassToken initTok = Peek();
                    if (initTok.Text == "[")
                    {
                        if (inferredType == "take") inferredType = "array";
                    }
                    else if (initTok.Text == "&" && Peek(1).Kind == GrassTokenKind.Identifier && inferredType == "take")
                    {
                        var targetSym = _symbols.Find(s => s.Name == Peek(1).Text);
                        if (targetSym != null && !string.IsNullOrEmpty(targetSym.TypeName))
                            inferredType = targetSym.TypeName + "*";
                    }
                    else if (inferredType == "take" && initTok.Kind == GrassTokenKind.Identifier)
                    {
                        if (_symbols.Exists(s => (s.Kind == GrassSymbolKind.Struct || s.Kind == GrassSymbolKind.Enum) && s.Name == initTok.Text))
                        {
                            inferredType = initTok.Text;
                        }
                    }

                    if (Peek().Text == ";" || Peek().Kind == GrassTokenKind.EndOfFile)
                    {
                        _errors.Add(new GrassSyntaxError(
                            $"Ожидалось значение или выражение для инициализации переменной '{varTok.Text}'",
                            varTok.Start, varTok.Length, varTok.Line, varTok.Column));
                    }
                    else
                    {
                        SkipExpression();
                    }
                }

                if (declType == "take" && !hasInitializer)
                {
                    _errors.Add(new GrassSyntaxError(
                        "Переменная через 'take' требует начального значения; укажите явный тип 'int', 'string' или другой тип",
                        varTok.Start, varTok.Length, varTok.Line, varTok.Column));
                }

                var sym = new GrassSymbol(
                    varTok.Text,
                    GrassSymbolKind.Variable,
                    inferredType,
                    varTok.Line,
                    varTok.Column,
                    varTok.Start,
                    varTok.Length,
                    _currentScope);
                _symbols.Add(sym);

                if (Peek().Text == ",")
                {
                    Advance();
                    continue;
                }
                break;
            }

            if (Peek().Text == ";")
            {
                Advance();
            }
        }

        private void ParseUseDirective()
        {
            GrassToken useTok = Advance(); // 'use'
            if (Peek().Text.StartsWith("utf-", StringComparison.OrdinalIgnoreCase))
            {
                Advance();
                if (Peek().Text == ";") Advance();
                return;
            }

            if (!Match("utf") && !Match("UTF"))
            {
                _errors.Add(new GrassSyntaxError(
                    "Ожидалась директива 'utf' после 'use' (например: 'use utf - 8;' или 'use utf - 2;')",
                    useTok.Start, useTok.Length, useTok.Line, useTok.Column));
                return;
            }

            if (Peek().Text == "-") Advance();

            GrassToken valTok = Peek();
            if (valTok.Kind == GrassTokenKind.Number || valTok.Kind == GrassTokenKind.Identifier || valTok.Kind == GrassTokenKind.String)
            {
                Advance();
            }
            else
            {
                _errors.Add(new GrassSyntaxError(
                    "Ожидался идентификатор раскладки или номер кодовой страницы после 'use utf -'",
                    valTok.Start, valTok.Length, valTok.Line, valTok.Column));
            }

            if (Peek().Text == ";") Advance();
        }

        private void SkipExpression()
        {
            int parens = 0;
            int brackets = 0;

            while (_index < _count)
            {
                GrassToken tok = Peek();
                if (tok.Kind == GrassTokenKind.EndOfFile) break;

                if (tok.Text == "(") parens++;
                else if (tok.Text == ")") { if (parens > 0) parens--; }
                else if (tok.Text == "[") brackets++;
                else if (tok.Text == "]") { if (brackets > 0) brackets--; }
                else if (parens == 0 && brackets == 0 && (tok.Text == ";" || tok.Text == "," || tok.Text == "{" || tok.Text == "}"))
                {
                    break;
                }
                Advance();
            }
        }
    }
}
