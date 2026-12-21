#!/usr/bin/env python3
"""Apply a narrow, idempotent patch to a private CUI v1.5.0 checkout."""
from pathlib import Path
import sys
p = Path(sys.argv[1]) / 'src/cui_text.c'
s = p.read_text()
old = '#define CUI_ATLAS_MIN 1024\n'
new = '#define CUI_ATLAS_MIN 512\n'
if s.count(old) == 1:
    p.write_text(s.replace(old, new, 1))
elif s.count(new) != 1:
    raise SystemExit('Unexpected CUI atlas definition; expected v1.5.0')
# Folio Violet caret-line pill and minimap viewport (idempotent); the same
# patch runs as the FetchContent patch step (cmake/patch-cui.cmake).
import subprocess
editor_patch = Path(__file__).resolve().parent.parent / 'cmake/patch-cui-editor.cmake'
subprocess.run(['cmake', '-DCUI_SRC=' + str(Path(sys.argv[1]).resolve()), '-P', str(editor_patch)], check=True)
