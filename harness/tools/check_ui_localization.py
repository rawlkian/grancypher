"""检查 UI 文案是否都在词典里（简体 = 键）。

用法：python harness/tools/check_ui_localization.py [源文件...]
默认检查 grancypher/host/settings_dialog.cc。
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DICTS = [
    ROOT / "grancypher" / "core" / "localization_catalog.inc",
    ROOT / "grancypher" / "core" / "localization_extra.inc",
]

# 词典每行形如 {"简", "繁", "En", "日"},  —— 把外层花括号换成方括号就是合法 JSON。
def load_keys():
    keys = set()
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
                print(f"!! 无法解析: {path.name}: {raw[:60]}", file=sys.stderr)
                continue
            if fields:
                keys.add(fields[0])
    return keys


# QString::fromUtf8("a" "b") / Tr("a")，允许跨行相邻字面量拼接。
LIT = r'"(?:[^"\\]|\\.)*"'
CALL = re.compile(r'(?:QString::fromUtf8|grancypher::Tr|Tr)\(\s*((?:' + LIT + r')(?:\s*' + LIT + r')*)\s*\)')
PIECE = re.compile(LIT)

def harvest(path):
    text = path.read_text(encoding="utf-8")
    out = []
    for m in CALL.finditer(text):
        joined = ""
        for piece in PIECE.finditer(m.group(1)):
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
        targets = [ROOT / "grancypher" / "host" / "settings_dialog.cc"]
    missing = []
    for path in targets:
        for line, text in harvest(path):
            if text in keys:
                continue
            if re.fullmatch(r"[0-9a-zA-Z_.,:/%()\-+#*=<>' ]*", text):
                continue  # 纯 ASCII，本来就不翻译
            missing.append((path.name, line, text))
    print(f"词典键数: {len(keys)}")
    print(f"缺失: {len(missing)}")
    for name, line, text in missing:
        print(f"{name}:{line}\t{text}")


main()
