"""Bundle desk enclosure source, STL, verified fit gauges and previews."""
from pathlib import Path
import hashlib
import json
import zipfile

HERE=Path(__file__).resolve().parent
OUTPUT=HERE.parents[1]/'output'/'case'


def package():
    OUTPUT.mkdir(parents=True,exist_ok=True)
    files=sorted(p for p in HERE.rglob('*') if p.is_file()
                 and '__pycache__' not in p.parts and p.suffix!='.zip'
                 and p.name!='manifest.json')
    manifest={'design':'JC4827W543C Quiet Desk V3 prototype','units':'mm',
              'main_printed_parts':4,'physical_fit_tested':False,
              'files':{p.relative_to(HERE).as_posix():hashlib.sha256(p.read_bytes()).hexdigest()
                       for p in files}}
    path=HERE/'manifest.json'
    path.write_text(json.dumps(manifest,indent=2),encoding='utf-8')
    archive=OUTPUT/'JC4827W543C-quiet-desk-v3-prototype.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for p in files+[path]:
            z.write(p,'JC4827W543C-quiet-desk-v3/'+p.relative_to(HERE).as_posix())
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None
        for name,digest in manifest['files'].items():
            assert hashlib.sha256(z.read('JC4827W543C-quiet-desk-v3/'+name)).hexdigest()==digest
    print(f'{archive}\n{archive.stat().st_size} bytes; {len(files)+1} files; hashes verified')


if __name__=='__main__': package()
