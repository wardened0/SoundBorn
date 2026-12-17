import pathlib,zipfile,sys
root=pathlib.Path(sys.argv[1])
with zipfile.ZipFile(f'release/SoundBorn-{sys.argv[2]}-win-x64.zip') as archive:
    expected=set()
    for name in archive.namelist():
        if name.endswith('/'): continue
        file=root/name.removeprefix('SoundBorn/')
        expected.add(file)
        if file.read_bytes()!=archive.read(name):
            raise RuntimeError(name)
    if '--exact' in sys.argv:
        extra={f for f in root.rglob('*') if f.is_file()}-expected
        if extra: raise RuntimeError(extra)
    print(len(expected),'payload files verified')
