import json
import re
import shutil
import subprocess
from pathlib import Path

VERSION = "4.4.0"

OOP_KEYWORDS = [
    "class", "struct", "enum", "namespace",
    "public", "private", "protected", "final", "static", "virtual", "override", "const",
    "new", "delete", "this", "self", "super",
    "import", "as", "using", "extends", "implements", "nullptr",
]

OOP_TYPES = [
    "vec", "vector", "String", "string", "byte", "char", "double", "float", "void",
]


def find_repo_root() -> Path:
    for base in (Path.cwd(), Path(__file__).resolve().parent, Path(r"C:\GrassGreen")):
        for p in [base, *base.parents]:
            if (p / "bin").is_dir() and ((p / "src").is_dir() or (p / "build.bat").is_file()):
                return p
    return Path.cwd()


def find_msbuild() -> Path | None:
    vswhere = Path(r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe")
    if vswhere.is_file():
        try:
            out = subprocess.check_output(
                [str(vswhere), "-latest", "-requires", "Microsoft.Component.MSBuild", "-find", r"MSBuild\**\Bin\MSBuild.exe"],
                text=True,
            ).strip()
            for line in out.splitlines():
                p = Path(line.strip())
                if p.is_file():
                    return p
        except Exception:
            pass

    for root in (
        Path(r"C:\Program Files\Microsoft Visual Studio"),
        Path(r"C:\Program Files (x86)\Microsoft Visual Studio"),
    ):
        if root.is_dir():
            for exe in root.rglob("MSBuild.exe"):
                if "Current" in str(exe):
                    return exe
    return None


def patch_vsixmanifest(proj_dir: Path) -> bool:
    updated = False
    for mf in proj_dir.rglob("*.vsixmanifest"):
        text = mf.read_text(encoding="utf-8-sig")
        new_text = re.sub(
            r'(<Identity\b[^>]*\bVersion=")[^"]+(")',
            rf'\g<1>{VERSION}\g<2>',
            text,
        )
        if new_text != text:
            mf.write_text(new_text, encoding="utf-8")
            print(f"[Manifest] Версия обновлена до {VERSION}: {mf.name}")
            updated = True
    for asm in proj_dir.rglob("AssemblyInfo.cs"):
        text = asm.read_text(encoding="utf-8-sig")
        new_text = re.sub(r'(Assembly(?:File)?Version\(")[^"]+("\))', rf'\g<1>{VERSION}.0\g<2>', text)
        if new_text != text:
            asm.write_text(new_text, encoding="utf-8")
    return updated


def patch_tmlanguage(proj_dir: Path) -> None:
    all_words = OOP_KEYWORDS + OOP_TYPES
    for tm in proj_dir.rglob("*.tmLanguage.json"):
        try:
            text = tm.read_text(encoding="utf-8-sig")
            # Добавляем недостающие ООП-слова рядом с while в regex-паттернах
            missing = [w for w in all_words if f"|{w}" not in text and f"({w}|" not in text]
            if missing and re.search(r'(?<=[\(\|])while(?=[\)\|])', text):
                inject = "|".join(missing)
                text = re.sub(r'(?<=[\(\|])while(?=[\)\|])', f"while|{inject}", text, count=1)
                tm.write_text(text, encoding="utf-8")
                print(f"[TextMate] Обновлён: {tm.name} (+{len(missing)} слов)")
        except Exception as e:
            print(f"[TextMate] Пропущен {tm.name}: {e}")


def patch_cs_collection(text: str, anchors: list[str], additions: list[str]) -> tuple[str, int]:
    added_count = 0

    def repl_braced(match: re.Match) -> str:
        nonlocal added_count
        block = match.group(0)
        if any(ch in block for ch in (";", "=", ":")):
            return block
        existing = set(re.findall(r'"([^"\\]+)"', block))
        if not all(a in existing for a in anchors):
            return block
        missing = [w for w in additions if w not in existing]
        if not missing:
            return block
        added_count += len(missing)
        extra = ", ".join(f'"{w}"' for w in missing)
        return block.replace(f'"{anchors[0]}"', f'"{anchors[0]}", {extra}', 1)

    text = re.sub(r'\{[^{}]*\}', repl_braced, text)

    # Также поддерживаем regex-строки вида \b(if|else|while|return)\b внутри .cs
    def repl_regex(match: re.Match) -> str:
        nonlocal added_count
        lit = match.group(0)
        if not all(re.search(rf'[\(\|]{a}[\)\|]', lit) for a in anchors):
            return lit
        missing = [w for w in additions if not re.search(rf'[\(\|]{w}[\)\|]', lit)]
        if not missing:
            return lit
        added_count += len(missing)
        extra = "|".join(missing)
        return re.sub(rf'(?<=[\(\|]){anchors[0]}(?=[\)\|])', f'{anchors[0]}|{extra}', lit, count=1)

    text = re.sub(r'@?"[^"\n]*\|[^"\n]*"', repl_regex, text)
    return text, added_count


def patch_csharp_mef(proj_dir: Path) -> dict[Path, str]:
    backups: dict[Path, str] = {}
    for cs in proj_dir.rglob("*.cs"):
        if any(part in ("bin", "obj") for part in cs.parts):
            continue
        orig = cs.read_text(encoding="utf-8-sig")
        patched, c1 = patch_cs_collection(orig, ["while", "return"], OOP_KEYWORDS)
        patched, c2 = patch_cs_collection(patched, ["int", "bool"], OOP_TYPES)
        if c1 + c2 > 0:
            backups[cs] = orig
            cs.write_text(patched, encoding="utf-8")
            print(f"[MEF C#] Обновлён {cs.name} (+{c1 + c2} слов)")
    return backups


def main() -> None:
    repo = find_repo_root()
    csprojs = [p for p in repo.rglob("*.csproj") if "grass" in p.name.lower()]
    if not csprojs:
        print("[Ошибка] Не найден .csproj проекта расширения Visual Studio.")
        input("Нажми Enter...")
        return

    proj = csprojs[0]
    proj_dir = proj.parent
    print(f"[Проект] {proj}")

    msbuild = find_msbuild()
    if not msbuild:
        print("[Ошибка] Не найден MSBuild.exe.")
        input("Нажми Enter...")
        return

    patch_vsixmanifest(proj_dir)
    patch_tmlanguage(proj_dir)
    backups = patch_csharp_mef(proj_dir)

    if not backups:
        print("[Инфо] Списки ключевых слов в .cs не подошли под шаблон (файлы: " +
              ", ".join(p.name for p in proj_dir.rglob("*.cs") if "obj" not in p.parts) + ").")

    # Очистка старых сборок, чтобы MSBuild точно не подсунул старый VSIX
    for sub in ("bin", "obj"):
        d = proj_dir / sub
        if d.is_dir():
            shutil.rmtree(d, ignore_errors=True)

    print("[MSBuild] Полная пересборка Release...")
    res = subprocess.run(
        [str(msbuild), str(proj), "/t:Rebuild", "/p:Configuration=Release", "/nologo", "/v:minimal"],
        cwd=proj_dir,
        check=False,
    )

    if res.returncode != 0:
        print("[Ошибка] Сборка не удалась, откатываю правки .cs...")
        for path, orig in backups.items():
            path.write_text(orig, encoding="utf-8")
        input("Нажми Enter...")
        return

    vsix_files = list((proj_dir / "bin").rglob("*.vsix"))
    if not vsix_files:
        print("[Ошибка] MSBuild завершился успешно, но .vsix не найден в bin/.")
        input("Нажми Enter...")
        return

    dst = repo / "bin" / f"GrassGreen-VS-{VERSION}.vsix"
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(vsix_files[0], dst)
    print(f"\n[Готово] Собран свежий VSIX: {dst}")
    input("Нажми Enter, чтобы закрыть окно...")


if __name__ == "__main__":
    main()