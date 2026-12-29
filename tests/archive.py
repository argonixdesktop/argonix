"""argonix-archive as Finder calls it"""
import os, pathlib, signal, subprocess, tempfile, zipfile
helper = pathlib.Path(__file__).resolve().parents[1] / 'build/rust/release/argonix-archive'

def run(verb, *paths):
    # as Dock starts Finder
    r = subprocess.run([helper, verb, *paths], capture_output=True, preexec_fn=lambda: signal.signal(signal.SIGCHLD, signal.SIG_IGN))
    made = [pathlib.Path(os.fsdecode(p)) for p in r.stdout.split(b'\0')[:-1]]
    assert (r.returncode == 0) == (len(made) == (len(paths) if verb == 'extract' else 1)), r
    return made

with tempfile.TemporaryDirectory() as tmp:
    root = pathlib.Path(tmp); left = lambda: {p.name for p in root.iterdir()}
    source = root / "Jo's $file.ZIP"
    with zipfile.ZipFile(source, 'w') as z: z.writestr('nested/hello.txt', 'hello')
    [one] = run('extract', source); assert one == root / source.stem; first = one / 'nested/hello.txt'; assert first.read_text() == 'hello'
    first.write_text('keep'); [two] = run('extract', source); assert first.read_text() == 'keep' and two.name == source.stem + ' 2' and (two / 'nested/hello.txt').read_text() == 'hello'
    bad = root / 'bad.zip'; bad.write_bytes(b'invalid'); before = left(); assert not run('extract', bad) and left() == before
    with zipfile.ZipFile(bad, 'w') as z: z.writestr('ordinary', 'partial'); z.writestr('../escaped', 'unsafe')
    assert not run('extract', bad) and left() == before and not (root.parent / 'escaped').exists()
    # one bad one does not keep the others from it
    assert [p.name for p in run('extract', source)] == [source.stem + ' 3']; r = subprocess.run([helper, 'extract', bad, source], capture_output=True); assert r.returncode == 1 and r.stdout.count(b'\0') == 1
    link = zipfile.ZipInfo('out'); link.create_system = 3; link.external_attr = 0o120777 << 16
    with zipfile.ZipFile(root / 'link.zip', 'w') as z: z.writestr(link, str(root)); z.writestr('out/through', 'unsafe')
    assert not run('extract', root / 'link.zip') and not (root / 'through').exists() and not (root / 'link').exists()
    # a list of files that names others
    (root / 'list.tar').write_text('#mtree\n./x type=file contents=/etc/passwd\n'); assert not run('extract', root / 'list.tar') and not (root / 'list').exists()
    # other kinds
    for name, how in (('a.tar', []), ('b.tar.gz', ['-z']), ('c.tar.xz', ['-J']), ('d.tar.zst', ['--zstd']), ('e.tgz', ['-z']), ('f.7z', ['--format', '7zip'])):
        subprocess.run(['bsdtar', *how, '-cf', root / name, '-C', one, 'nested'], check=True); [d] = run('extract', root / name); assert d.name == name[0] and (d / 'nested/hello.txt').read_text() == 'keep', name
    # made: names that could mean something else, a folder, a link, a file that may be run
    w = root / 'work'; w.mkdir(); (w / '-rf').write_text('dash'); (w / '@list').write_text('at'); (w / 'ä 日本.txt').write_text('ä'); (w / 'dir/deep').mkdir(parents=True); (w / 'dir/deep/x').write_text('x'); (w / 'dir/up').symlink_to('./deep/x')
    (w / 'run').write_text('#!/bin/sh\n'); (w / 'run').chmod(0o755); (w / 'empty').mkdir()
    [z] = run('zip', *sorted(w.iterdir())); assert z == w / 'Archive.zip'; names = sorted(zipfile.ZipFile(z).namelist())
    assert names == sorted(['-rf', '@list', 'ä 日本.txt', 'dir/', 'dir/deep/', 'dir/deep/x', 'dir/up', 'run', 'empty/']), names
    [d] = run('extract', z); assert (d / '-rf').read_text() == 'dash' and os.readlink(d / 'dir/up') == './deep/x' and os.access(d / 'run', os.X_OK) and (d / 'ä 日本.txt').read_text() == 'ä' and (d / 'empty').is_dir()
    assert [p.name for p in run('zip', w / 'ä 日本.txt') + run('zip', w / 'ä 日本.txt') + run('zip', w / 'dir')] == ['ä 日本.txt.zip', 'ä 日本.txt 2.zip', 'dir.zip']
    os.chdir(w); assert run('zip', '-rf')[0].name == '-rf.zip'
    before = {p.name for p in w.iterdir()}; (root / 'other').mkdir(); (root / 'other/run').write_text('2')
    assert not run('zip', w / 'run', w / 'gone') and not run('zip', w / 'run', root / 'other/run') and {p.name for p in w.iterdir()} == before
    assert len(zipfile.ZipFile(run('zip', w / 'run', root / 'other')[0]).namelist()) == 3
    many = root / 'many'; many.mkdir(); [(many / f'{i:05}').write_text('') for i in range(5000)]; assert len(zipfile.ZipFile(run('zip', *many.iterdir())[0]).namelist()) == 5000
    (w / 'dir').chmod(0o500); assert not run('zip', w / 'dir/deep'); (w / 'dir').chmod(0o700)
print('PASS: archives')
