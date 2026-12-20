#!/usr/bin/env python3
"""建置離線頁。給群裡的壓縮檔只包含簡體自檢頁與純文字步驟。"""
import argparse
from hashlib import sha256
from pathlib import Path
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

SRC = Path(__file__).resolve().parent


def page(name, extra):
    template = (SRC / (name + '.html')).read_text(encoding='utf-8')
    for key, file in {'STYLE': 'ui.css', 'CORE': 'core.js', **extra, 'APP': name + '.js'}.items():
        tag = '/* ' + key + ' */'
        if template.count(tag) != 1:
            raise ValueError(tag)
        template = template.replace(tag, (SRC / file).read_text(encoding='utf-8'))
    return template.encode('utf-8')


def build(dest):
    dest.mkdir(parents=True, exist_ok=True)
    public = {'扩展坞自检.html': page('field', {'READER': 'read.js'}),
              '群内排查.txt': (SRC / 'group.txt').read_bytes()}
    owner = {'回報匯總.html': page('owner', {'BATCH': 'batch.js'})}
    files = {**public, **owner}
    for name, data in files.items():
        (dest / name).write_bytes(data)
    bundle = dest / 'S3扩展坞自检.zip'
    with ZipFile(bundle, 'w') as z:
        for name, data in public.items():
            item = ZipInfo(name, date_time=(2026, 12, 20, 0, 0, 0))
            item.create_system = 3
            item.external_attr = 0o100644 << 16
            z.writestr(item, data, compress_type=ZIP_DEFLATED)
    files[bundle.name] = bundle.read_bytes()
    sums = ''.join(sha256(data).hexdigest() + '  ' + name + '\n' for name, data in files.items())
    (dest / 'SHA256SUMS').write_text(sums, encoding='utf-8')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    build(parser.parse_args().output)
