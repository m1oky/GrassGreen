const vscode = require('vscode');
const fs = require('fs');
const path = require('path');

const KEYWORDS = [
  'class', 'struct', 'enum', 'public', 'private', 'protected', 'final',
  'static', 'virtual', 'override', 'const', 'new', 'delete', 'this',
  'namespace', 'using', 'import', 'as', 'extends', 'implements',
  'vec', 'take', 'fn', 'func', 'alt', 'int', 'float', 'double',
  'bool', 'char', 'byte', 'void', 'string', 'String', 'gout', 'gin',
  'return', 'if', 'else', 'while', 'for', 'break', 'continue',
  'true', 'false', 'null', 'nullptr', 'len', 'substr', 'contains'
];

const VEC_METHODS = [
  { name: 'push', detail: 'void push(item)' },
  { name: 'pop', detail: 'void pop()' },
  { name: 'size', detail: 'int size()' },
  { name: 'clear', detail: 'void clear()' },
  { name: 'empty', detail: 'bool empty()' }
];

function collectSources(doc) {
  const visited = new Set();
  const texts = [];

  function visit(filePath, content) {
    const key = filePath || '__untitled__';
    if (visited.has(key)) return;
    visited.add(key);
    texts.push(content);

    if (!filePath) return;
    const baseDir = path.dirname(filePath);
    const dirRegex = /!([A-Za-z_][A-Za-z0-9_]*)!/g;
    let m;
    while ((m = dirRegex.exec(content)) !== null) {
      const modName = m[1];
      if (modName === 'GrassGreen') continue;
      const candidates = [
        path.join(baseDir, modName + '.grass'),
        path.join('C:\\GrassGreen\\stdlib', modName + '.grass')
      ];
      for (const cand of candidates) {
        if (fs.existsSync(cand)) {
          try {
            visit(cand, fs.readFileSync(cand, 'utf8'));
          } catch (_) {}
          break;
        }
      }
    }
  }

  visit(doc.uri.fsPath, doc.getText());
  return texts.join('\n');
}

function parseSymbols(source) {
  const vars = new Map();
  const classes = new Map();
  const enums = new Map();
  const funcs = new Map();

  // Parse enums
  const enumRegex = /\benum\s+(?:class\s+)?([A-Za-z_][A-Za-z0-9_]*)\s*\{([^}]*)\}/g;
  let m;
  while ((m = enumRegex.exec(source)) !== null) {
    const enumName = m[1];
    const items = m[2]
      .split(',')
      .map(s => s.replace(/\/\/.*$/gm, '').split('=')[0].trim())
      .filter(Boolean);
    enums.set(enumName, items);
  }

  // Parse classes and structs
  const classRegex = /\b(?:public|private|final|\s)*\b(?:class|struct)\s+([A-Za-z_][A-Za-z0-9_]*)[^{]*\{/g;
  while ((m = classRegex.exec(source)) !== null) {
    const clsName = m[1];
    let depth = 1;
    let idx = classRegex.lastIndex;
    while (idx < source.length && depth > 0) {
      if (source[idx] === '{') depth++;
      else if (source[idx] === '}') depth--;
      idx++;
    }
    const body = source.slice(classRegex.lastIndex, idx - 1);
    const members = [];

    const fieldLineRegex = /(?:public|private|protected|final|static|\s)*\b(vec\s*<[^>]+>|[A-Za-z_][A-Za-z0-9_]*)\s*\*?\s*([^;{}()\n]+);/g;
    let fm;
    while ((fm = fieldLineRegex.exec(body)) !== null) {
      const ftype = fm[1].replace(/\s+/g, '');
      if (['return', 'if', 'while', 'for', 'else', 'break', 'continue'].includes(ftype)) continue;
      for (const part of fm[2].split(',')) {
        const cleaned = part.split('=')[0].replace(/\*/g, '').trim();
        const idMatch = cleaned.match(/^([A-Za-z_][A-Za-z0-9_]*)$/);
        if (idMatch && !KEYWORDS.includes(idMatch[1])) {
          members.push({ name: idMatch[1], type: ftype, kind: 'field' });
        }
      }
    }

    const methodRegex = /(?:public|private|protected|virtual|override|static|\s)*\b([A-Za-z_][A-Za-z0-9_<>]*)\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(([^)]*)\)/g;
    let mm;
    while ((mm = methodRegex.exec(body)) !== null) {
      if (!['if', 'while', 'for', 'switch', 'return'].includes(mm[2])) {
        members.push({ name: mm[2], type: `${mm[1]} ${mm[2]}(${mm[3]})`, kind: 'method' });
      }
    }

    classes.set(clsName, members);
  }

  // Parse variables and arrays
  const varPatterns = [
    /\btake\s+([A-Za-z_][A-Za-z0-9_]*)\s*=\s*new\s+([A-Za-z_][A-Za-z0-9_]*)/g,
    /\btake\s+([A-Za-z_][A-Za-z0-9_]*)\s*=\s*\[/g,
    /\b(vec\s*<[^>]+>)\s+([A-Za-z_][A-Za-z0-9_]*)/g,
    /\b(int|float|double|bool|char|byte|string|String|[A-Z][A-Za-z0-9_]*)\s+([A-Za-z_][A-Za-z0-9_]*)\s*(?:=|;|\()/g,
    /\btake\s+([A-Za-z_][A-Za-z0-9_]*)\s*=/g
  ];

  while ((m = varPatterns[0].exec(source)) !== null) vars.set(m[1], m[2]);
  while ((m = varPatterns[1].exec(source)) !== null) vars.set(m[1], 'vec');
  while ((m = varPatterns[2].exec(source)) !== null) vars.set(m[2], m[1].replace(/\s+/g, ''));
  while ((m = varPatterns[3].exec(source)) !== null) {
    if (!KEYWORDS.includes(m[2]) && !classes.has(m[2])) {
      vars.set(m[2], m[1]);
    }
  }
  while ((m = varPatterns[4].exec(source)) !== null) {
    if (!vars.has(m[1])) vars.set(m[1], 'take');
  }

  // Parse top-level functions
  const fnRegex = /\b(?:take|fn|func|void|int|float|double|bool|string|String|[A-Z][A-Za-z0-9_]*)\s+([a-z_][A-Za-z0-9_]*)\s*\(([^)]*)\)\s*\{/g;
  while ((m = fnRegex.exec(source)) !== null) {
    if (!['if', 'while', 'for', 'switch'].includes(m[1])) {
      funcs.set(m[1], `${m[1]}(${m[2]})`);
    }
  }

  return { vars, classes, enums, funcs };
}

function findEnclosingClass(doc, position) {
  const textBefore = doc.getText(new vscode.Range(new vscode.Position(0, 0), position));
  const matches = [...textBefore.matchAll(/\b(?:class|struct)\s+([A-Za-z_][A-Za-z0-9_]*)/g)];
  return matches.length ? matches[matches.length - 1][1] : null;
}

function activate(context) {
  const provider = vscode.languages.registerCompletionItemProvider(
    'grassgreen',
    {
      provideCompletionItems(document, position) {
        const linePrefix = document.lineAt(position).text.slice(0, position.character);
        const fullSource = collectSources(document);
        const { vars, classes, enums, funcs } = parseSymbols(fullSource);

        // Namespace / Enum / Static Class :: completion
        const scopeMatch = linePrefix.match(/([A-Za-z_][A-Za-z0-9_]*)::$/);
        if (scopeMatch) {
          const owner = scopeMatch[1];
          if (enums.has(owner)) {
            return enums.get(owner).map(item => {
              const ci = new vscode.CompletionItem(item, vscode.CompletionItemKind.EnumMember);
              ci.detail = `${owner}::${item}`;
              return ci;
            });
          }
          if (classes.has(owner)) {
            return classes.get(owner).map(mem => {
              const kind = mem.kind === 'method'
                ? vscode.CompletionItemKind.Method
                : vscode.CompletionItemKind.Field;
              const ci = new vscode.CompletionItem(mem.name, kind);
              ci.detail = mem.type;
              return ci;
            });
          }
          return [];
        }

        // Member access . or -> completion
        const memberMatch = linePrefix.match(/([A-Za-z_][A-Za-z0-9_]*)(?:\[[^\]]*\])?(?:\.|->)$/);
        if (memberMatch) {
          const target = memberMatch[1];
          let targetType = null;

          if (target === 'this' || target === 'self') {
            targetType = findEnclosingClass(document, position);
          } else if (enums.has(target)) {
            return enums.get(target).map(item => {
              const ci = new vscode.CompletionItem(item, vscode.CompletionItemKind.EnumMember);
              ci.detail = `${target}.${item}`;
              return ci;
            });
          } else if (vars.has(target)) {
            targetType = vars.get(target);
            if (linePrefix.includes(']')) {
              const vecInner = targetType.match(/^vec<(.+)>$/);
              if (vecInner) targetType = vecInner[1];
            }
          } else if (classes.has(target)) {
            targetType = target;
          }

          if (targetType && targetType.startsWith('vec')) {
            return VEC_METHODS.map(m => {
              const ci = new vscode.CompletionItem(m.name, vscode.CompletionItemKind.Method);
              ci.detail = m.detail;
              return ci;
            });
          }

          if (targetType && classes.has(targetType)) {
            return classes.get(targetType).map(mem => {
              const kind = mem.kind === 'method'
                ? vscode.CompletionItemKind.Method
                : vscode.CompletionItemKind.Field;
              const ci = new vscode.CompletionItem(mem.name, kind);
              ci.detail = mem.type;
              return ci;
            });
          }
          return [];
        }

        // General completion: variables, arrays, classes, enums, functions, keywords
        const items = [];

        for (const [name, type] of vars.entries()) {
          const ci = new vscode.CompletionItem(name, vscode.CompletionItemKind.Variable);
          ci.detail = type;
          ci.sortText = '0_' + name;
          items.push(ci);
        }

        for (const [name, sig] of funcs.entries()) {
          const ci = new vscode.CompletionItem(name, vscode.CompletionItemKind.Function);
          ci.detail = sig;
          ci.sortText = '1_' + name;
          items.push(ci);
        }

        for (const clsName of classes.keys()) {
          const ci = new vscode.CompletionItem(clsName, vscode.CompletionItemKind.Class);
          ci.detail = 'class ' + clsName;
          ci.sortText = '2_' + clsName;
          items.push(ci);
        }

        for (const enumName of enums.keys()) {
          const ci = new vscode.CompletionItem(enumName, vscode.CompletionItemKind.Enum);
          ci.detail = 'enum ' + enumName;
          ci.sortText = '2_' + enumName;
          items.push(ci);
        }

        for (const kw of KEYWORDS) {
          const ci = new vscode.CompletionItem(kw, vscode.CompletionItemKind.Keyword);
          ci.sortText = '3_' + kw;
          items.push(ci);
        }

        return items;
      }
    },
    '.',
    '>',
    ':'
  );

  context.subscriptions.push(provider);
}

function deactivate() {}

module.exports = { activate, deactivate };
