"""Puts the pieces of an .apk together: what aapt2 made, the classes, the libraries and the game's files. Nothing that is read from inside the file while playing is compressed.
usage: python apk.py <from aapt2> <classes.dex> <folder with lib/<abi>/*.so> <out.apk> [<name in assets>=<file> ...]"""
import os, sys, zipfile


def main(base, dex, libs, out, *assets):
    with zipfile.ZipFile(base) as b, zipfile.ZipFile(out, "w", zipfile.ZIP_STORED, allowZip64=False) as o:
        def put(name, file=None, data=None, kind=zipfile.ZIP_STORED):
            i = zipfile.ZipInfo(name, (2020, 1, 1, 0, 0, 0))
            i.compress_type, i.external_attr = kind, 0o644 << 16
            if data is not None: o.writestr(i, data); return
            i.file_size = os.path.getsize(file)
            with open(file, "rb") as f, o.open(i, "w") as t:
                while d := f.read(1 << 22): t.write(d)
        for i in b.infolist(): put(i.filename, data=b.read(i), kind=i.compress_type)
        put("classes.dex", data=open(dex, "rb").read(), kind=zipfile.ZIP_DEFLATED)
        for r, _, fs in os.walk(os.path.join(libs, "lib")):
            for f in sorted(fs): put(os.path.relpath(os.path.join(r, f), libs).replace("\\", "/"), os.path.join(r, f))
        for a in assets:
            name, file = a.split("=", 1)
            put("assets/" + name, file)


if __name__ == "__main__":
    if len(sys.argv) < 5: sys.exit(__doc__)
    main(*sys.argv[1:])
