"""Rebuild only R8 assets on a separate copy of the R7 audit baseline. No external packages."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess, sys, hashlib, json

def sha(p): return hashlib.sha256(p.read_bytes()).hexdigest()

def main(src,dst):
    assert __debug__, "Enable validation, no -O"
    assert not dst.is_relative_to(src) and not src.is_relative_to(dst)
    here=Path(__file__).resolve().parent
    def run(tool,*args):
        subprocess.run([sys.executable,"-B",str(here/tool),*map(str,args)],check=True)
    with TemporaryDirectory() as t:
        out=Path(t)/"overlay"
        run('gdm_faceplate.py',src,out)
        run('r8_gpe_knobs.py',src/'controls',out/'controls')
        run('bench_posts.py',out/'lab_scene.glb')
        run('r8_supports.py',out/'lab_scene.glb',Path(t)/'revised.glb')
        (Path(t)/'revised.glb').replace(out/'lab_scene.glb')
        assets=[p.relative_to(out) for p in out.rglob('*.glb')]
        assert len(assets)==10
        for p in assets:
            assert not (dst/p).is_symlink() and (not (dst/p).exists() or
                (not (dst/p).samefile(src/p) and sha(dst/p) in (sha(src/p),sha(out/p)))),p
        for p in sorted(assets):
            target=dst/p
            target.parent.mkdir(parents=True,exist_ok=True)
            if not target.exists() or sha(target)!=sha(out/p):
                tmp=target.with_suffix('.r8.export')
                with tmp.open('xb') as f:f.write((out/p).read_bytes())
                tmp.replace(target)
            assert sha(target)==sha(out/p)
            print('R8',p.as_posix(),sha(target))
if __name__=='__main__':
    if len(sys.argv)!=3: raise SystemExit('Usage: python tools/rebuild_r8.py R7_ASSETS SEPARATE_R8_ASSETS')
    main(*[Path(p).resolve() for p in sys.argv[1:]])

