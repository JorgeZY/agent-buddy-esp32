"""Produce a self-contained printable prototype archive with source and checks."""
from pathlib import Path
import hashlib
import json
import zipfile

HERE = Path(__file__).resolve().parent
OUTPUT = HERE.parents[1] / 'output' / 'case'


def package():
    OUTPUT.mkdir(parents=True, exist_ok=True)
    files = [p for p in HERE.rglob('*') if p.is_file()
             and '__pycache__' not in p.parts and p.suffix != '.zip'
             and p.name != 'manifest.json']
    manifest = {'design': 'JC4827W543C snap-fit v2 prototype', 'units': 'mm',
                'printed_main_pieces': 9, 'physical_fit_tested': False,
                'files': {p.relative_to(HERE).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
                          for p in sorted(files)}}
    manifest_path = HERE / 'manifest.json'
    manifest_path.write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding='utf-8')
    archive = OUTPUT / 'JC4827W543C-snapfit-v2-prototype.zip'
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as z:
        for p in sorted(files + [manifest_path]):
            z.write(p, 'JC4827W543C-snapfit-v2/' + p.relative_to(HERE).as_posix())
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None
        for name, digest in manifest['files'].items():
            assert hashlib.sha256(z.read('JC4827W543C-snapfit-v2/' + name)).hexdigest() == digest
    print(f'{archive}\n{archive.stat().st_size} bytes; {len(files) + 1} files; archive hashes verified')


if __name__ == '__main__':
    package()
