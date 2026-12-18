#!/usr/bin/env python3
"""Regenerates docs/mcr/MRE_API_MATRIX.md from the MRE_ROW(...) tables in
src/mcr/runtime/mre_api_gfx.c and mre_api_sys.c, so the document and the code
cannot disagree.

    python3 tools/gen_api_matrix.py
"""
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FILES = ["src/mcr/runtime/mre_api_gfx.c", "src/mcr/runtime/mre_api_sys.c"]
SUB = {"G": "graphics", "SY": "system", "ME": "memory", "TI": "timer", "FI": "file",
       "SO": "sound", "RE": "resource"}
EV = {"C": "CONFIRMED", "S": "STRONGLY_SUPPORTED", "I": "INFERRED", "U": "UNKNOWN"}
ROW = re.compile(r'MRE_ROW\("([^"]+)",\s*(\w+),\s*(\w+),\s*(\w+),\s*"((?:[^"\\]|\\.)*)"\)')

rows = []
for rel in FILES:
    text = open(os.path.join(ROOT, rel), encoding="utf-8").read()
    for name, sub, ev, fn, note in ROW.findall(text):
        rows.append((name, SUB.get(sub, sub), EV.get(ev, ev), note.replace("\\\\", "\\"), rel))

out = ["# MRE API matrix", "",
       "Sinh tự động bởi `tools/gen_api_matrix.py` từ các bảng `MRE_ROW` trong",
       "`src/mcr/runtime/mre_api_gfx.c` và `mre_api_sys.c`. Đừng sửa tay.", "",
       "Nhãn: **CONFIRMED** (chữ ký và ý nghĩa từ header SDK), **STRONGLY_SUPPORTED**",
       "(header + hành vi game khớp), **INFERRED** (header cho hình dạng, ý nghĩa đọc từ",
       "game hoặc OS này chưa làm được: không SIM, không mạng, chưa có âm thanh),",
       "**UNKNOWN** (không có header; chỉ biết tên và cách game gọi, nên trả lời trung",
       "tính và ghi lại khoảng trống thay vì đoán).",
       "Header tham chiếu: `gtrxAC/mre-makefile/sdk/include` (chỉ đọc chữ ký, không chép code).",
       "", "Import không có trong bảng: trả 0 và được đếm là *unanswered*.", "",
       "Tổng: %d hàm." % len(rows), "",
       "| Import | Nhóm | Bằng chứng | Ghi chú |", "|---|---|---|---|"]
for name, sub, ev, note, _ in rows:
    out.append("| `%s` | %s | %s | %s |" % (name, sub, ev, note.replace("|", "\\|")))
path = os.path.join(ROOT, "docs/mcr/MRE_API_MATRIX.md")
open(path, "w", encoding="utf-8").write("\n".join(out) + "\n")
print("wrote %s (%d rows)" % (path, len(rows)))
