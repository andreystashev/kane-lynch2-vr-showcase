from pathlib import Path
import json
import sys

root = Path(__file__).resolve().parents[1]
translations = json.loads((root / 'locales/ru.json').read_text(encoding='utf-8'))
lines = ['#pragma once', 'namespace KL2Locale {']
for key, value in translations.items():
    prefix = key.split('_')[0]
    if not key.isidentifier() or prefix not in ('u8', 'L') or not isinstance(value, str):
        raise ValueError(key)
    lines.append(f'inline constexpr auto& {key} = {prefix}{json.dumps(value)};')
lines.append('}')
Path(sys.argv[1]).write_text('\n'.join(lines)+'\n', encoding='ascii')
