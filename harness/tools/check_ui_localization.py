"""检查 UI 文案是否都在词典里（简体 = 键）。

用法：python harness/tools/check_ui_localization.py [源文件...]
默认检查 grancypher/host 下全部 C++ 界面源码。
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DICTS = [
    ROOT / "grancypher" / "core" / "localization_catalog.inc",
    ROOT / "grancypher" / "core" / "localization_extra.inc",
    ROOT / "grancypher" / "core" / "localization_release.inc",
]

# 词典每行形如 {"简", "繁", "En", "日"},  —— 把外层花括号换成方括号就是合法 JSON。
def load_keys():
    keys = set()
    records = {}
    for path in DICTS:
        for raw in path.read_text(encoding="utf-8").splitlines():
            line = raw.strip()
            if not line.startswith('{"'):
                continue
            line = line.rstrip().rstrip(",")
            if not line.endswith("}"):
                continue
            candidate = "[" + line[1:-1] + "]"
            try:
                fields = json.loads(candidate)
            except json.JSONDecodeError:
                raise ValueError(f"无法解析词典: {path.name}: {raw[:60]}")
            if len(fields) != 4 or any(not isinstance(s, str) or not s for s in fields):
                raise ValueError(f"译文缺失: {path.name}: {raw[:60]}")
            if fields[0] in records:
                raise ValueError(f"重复词条: {path.name}: {fields[0]}")
            placeholders = lambda s: sorted(re.findall(r"%[1-9]|\{\d+\}", s))
            if any(placeholders(s) != placeholders(fields[0]) for s in fields[1:]):
                raise ValueError(f"占位符不一致: {path.name}: {fields[0]}")
            records[fields[0]] = fields
            if fields:
                keys.add(fields[0])
    return keys


# QString::fromUtf8("a" "b") / Tr("a")，允许跨行相邻字面量拼接。
LIT = r'"(?:[^"\\]|\\.)*"'
CALL = re.compile(r'(?:QString::fromUtf8|QStringLiteral|Utf8|grancypher::Tr|Tr|startup_notice|message)\(\s*((?:' + LIT + r')(?:\s*' + LIT + r')*)\s*\)'
                  r'|(?:Label|Button)\(\s*[^,\n]+,\s*((?:' + LIT + r')(?:\s*' + LIT + r')*)(?=\s*[,\)])')
PIECE = re.compile(LIT)

def harvest(path):
    text = path.read_text(encoding="utf-8")
    out = []
    for m in CALL.finditer(text):
        joined = ""
        for piece in PIECE.finditer(m.group(1) or m.group(2)):
            s = piece.group(0)[1:-1]
            joined += json.loads('"' + s + '"')
        if joined:
            line = text[:m.start()].count("\n") + 1
            out.append((line, joined))
    return out


def main():
    keys = load_keys()
    targets = [Path(a) if Path(a).is_absolute() else ROOT / a for a in sys.argv[1:]]
    if not targets:
        targets = sorted(p for p in (ROOT / "grancypher" / "host").iterdir()
                         if p.suffix in (".cc", ".h"))
    missing = []
    for path in targets:
        for line, text in harvest(path):
            if text in keys:
                continue
            if not re.search(r"[\u4e00-\u9fff]", text):
                continue  # Symbols, URLs, stylesheets and technical identifiers.
            if text in {"简体中文", "繁體中文", "日本語"}:
                continue  # Language names are intentionally displayed natively.
            missing.append((path.name, line, text))
    print(f"词典键数: {len(keys)}")
    print(f"缺失: {len(missing)}")
    for name, line, text in missing:
        print(f"{name}:{line}\t{text}")
    return bool(missing)


if __name__ == "__main__":
    sys.exit(main())
