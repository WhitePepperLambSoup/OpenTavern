"""Makes the .ipa for your own iPhone or iPad, on Windows or anywhere else: the app that build_ios.sh made (or the zip the workflow on GitHub made),
with the files made from your own install, the name and picture you want, and your signature. Nothing of it is sent anywhere.

usage: python ios_app.py <OpenTavern.app or OpenTavern-ios.zip> <folder for your signing files> <out.ipa> [--title name] [--icon picture] [--no-data]

The folder for the signing files:
- key.pem and request.csr: made here the first time (needs openssl). Upload request.csr on developer.apple.com as a new certificate.
- the certificate you then download from there (*.cer), and a provisioning profile for the app (*.mobileprovision) that names it and your device.
Signing needs rcodesign (the program of apple-codesign) on the PATH, or its place in RCODESIGN; the icon needs Pillow."""
import argparse, base64, glob, io, os, plistlib, re, shutil, subprocess, sys, zipfile

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def stop(t): sys.exit("ios_app: " + t)


def keys(folder):
    """The private key and the request for a certificate; made once, kept in the folder."""
    key, csr = os.path.join(folder, "key.pem"), os.path.join(folder, "request.csr")
    if os.path.exists(key): return key
    os.makedirs(folder, exist_ok=True)
    ssl = os.environ.get("OPENSSL") or shutil.which("openssl")
    if not ssl: stop("openssl is needed once, to make the key")
    cfg = os.path.join(folder, "request.cnf")                   # some builds of openssl look for a configuration that is not there
    with open(cfg, "w") as f: f.write("[req]\ndistinguished_name = dn\nprompt = no\n[dn]\nCN = OpenTavern signing\n")
    r = subprocess.run([ssl, "req", "-new", "-newkey", "rsa:2048", "-nodes", "-config", cfg, "-keyout", key, "-out", csr], capture_output=True, text=True)
    os.remove(cfg)
    if r.returncode: stop("openssl: " + r.stderr[-500:])
    print("made %s and %s: upload request.csr on developer.apple.com when you make the certificate" % (key, csr))
    return key


def profile(folder):
    """What the provisioning profile says: it is a signed message around a property list."""
    p = sorted(glob.glob(os.path.join(folder, "*.mobileprovision")), key=os.path.getmtime)
    if not p: return None, None
    b = open(p[-1], "rb").read()
    i, j = b.find(b"<?xml"), b.find(b"</plist>")
    if i < 0 or j < 0: stop("cannot read " + p[-1])
    return p[-1], plistlib.loads(b[i:j + 8])


def pem(der): return "-----BEGIN CERTIFICATE-----\n" + "\n".join(re.findall(".{1,64}", base64.b64encode(der).decode())) + "\n-----END CERTIFICATE-----\n"


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("app"); a.add_argument("sign"); a.add_argument("out")
    a.add_argument("--title", default="OpenTavern"); a.add_argument("--icon"); a.add_argument("--no-data", action="store_true")
    a = a.parse_args()
    key = keys(a.sign)
    prof_file, prof = profile(a.sign)
    cers = sorted(glob.glob(os.path.join(a.sign, "*.cer")), key=os.path.getmtime)
    if not prof or not cers: stop("the folder %s still needs the certificate (*.cer) and the profile (*.mobileprovision) from developer.apple.com" % a.sign)
    cer = open(cers[-1], "rb").read()
    if cer.startswith(b"-----BEGIN"): cer = base64.b64decode("".join(l for l in cer.decode().splitlines() if not l.startswith("-----")))
    if not any(bytes(c) == cer for c in prof.get("DeveloperCertificates", [])): stop("the profile does not name the certificate %s: make the profile anew and tick it" % cers[-1])
    ent = prof["Entitlements"]
    team = prof["TeamIdentifier"][0]
    ident = ent["application-identifier"].split(".", 1)[1]
    if "*" in ident: ident = "io.github.opentavern"
    print("profile %r, team %s, app %s, %d device(s), valid until %s%s" % (prof.get("Name"), team, ident, len(prof.get("ProvisionedDevices", [])), prof.get("ExpirationDate"),
          ", with more memory" if ent.get("com.apple.developer.kernel.increased-memory-limit") else ""))

    work = os.path.join(HERE, "work", "ios", "pack")
    shutil.rmtree(work, ignore_errors=True)
    app = os.path.join(work, "Payload", "OpenTavern.app")
    if a.app.lower().endswith(".zip"):
        with zipfile.ZipFile(a.app) as z:
            for i in z.infolist():                              # the symbols stay on this computer, for reading where a crash was
                if i.filename.startswith(("OpenTavern.app/", "OpenTavern.app.dSYM/")) and not i.is_dir():
                    t = os.path.join(work, "Payload" if i.filename.startswith("OpenTavern.app/") else os.pardir, *i.filename.split("/"))
                    os.makedirs(os.path.dirname(t), exist_ok=True)
                    with z.open(i) as s, open(t, "wb") as d: shutil.copyfileobj(s, d)
    else: shutil.copytree(a.app, app)
    if not os.path.exists(os.path.join(app, "OpenTavern")): stop("no OpenTavern.app in " + a.app)
    shutil.rmtree(os.path.join(app, "_CodeSignature"), ignore_errors=True)
    if os.path.exists(os.path.join(app, "embedded.mobileprovision")): os.remove(os.path.join(app, "embedded.mobileprovision"))

    info = plistlib.load(open(os.path.join(app, "Info.plist"), "rb"))
    info.update(CFBundleIdentifier=ident, CFBundleDisplayName=a.title, CFBundleName=a.title[:15])
    if a.icon and os.path.exists(a.icon):                       # loose pictures: the asset catalogue of Xcode is not needed for them
        from PIL import Image
        im = Image.open(a.icon).convert("RGB")
        s = min(im.size); im = im.crop(((im.width - s) // 2, (im.height - s) // 2, (im.width + s) // 2, (im.height + s) // 2))
        for n, px in (("AppIcon60x60@2x", 120), ("AppIcon60x60@3x", 180), ("AppIcon76x76@2x~ipad", 152), ("AppIcon83.5x83.5@2x~ipad", 167)):
            im.resize((px, px), Image.LANCZOS).save(os.path.join(app, n + ".png"))
        info["CFBundleIcons"] = {"CFBundlePrimaryIcon": {"CFBundleIconFiles": ["AppIcon60x60"]}}
        info["CFBundleIcons~ipad"] = {"CFBundlePrimaryIcon": {"CFBundleIconFiles": ["AppIcon60x60", "AppIcon76x76", "AppIcon83.5x83.5"]}}
    plistlib.dump(info, open(os.path.join(app, "Info.plist"), "wb"))
    if not a.no_data:
        for name, src in (("tavern.pak", "tavern_phone.pak"), ("tavern.rules", "tavern.rules"), ("brain.net", "brain.net")):
            p = os.path.join(HERE, "work", src)
            if os.path.exists(p): shutil.copyfile(p, os.path.join(app, name))
            elif name != "brain.net": stop("work\\%s is missing (tools/pack_phone.py makes the pack for phones)" % src)
    shutil.copyfile(prof_file, os.path.join(app, "embedded.mobileprovision"))

    keep = {k: v for k, v in ent.items() if "*" not in str(v)}   # what the profile allows, without its wildcards
    keep["application-identifier"] = team + "." + ident
    with open(os.path.join(work, "entitlements.plist"), "wb") as f: plistlib.dump(keep, f)
    with open(os.path.join(work, "cert.pem"), "w") as f: f.write(pem(cer))
    rc = os.environ.get("RCODESIGN") or shutil.which("rcodesign") or os.path.join(HERE, "work", "ios", "tools", "bin", "rcodesign.exe")
    if not os.path.exists(rc) and not shutil.which(rc): stop("rcodesign not found")
    # rcodesign reads a colon in this setting as the start of the part of the app it is for, so a drive letter makes it pass the entitlements by
    # without a word (also behind "main:"): the name is given without a folder, from the folder it is in
    r = subprocess.run([rc, "sign", "--pem-file", os.path.abspath(key), "--pem-file", "cert.pem", "--team-name", team, "--entitlements-xml-file", "entitlements.plist", os.path.abspath(app)],
                       capture_output=True, text=True, cwd=work)
    if r.returncode: stop("signing failed:\n" + (r.stderr or r.stdout)[-3000:])
    r = subprocess.run([rc, "print-signature-info", os.path.join(app, "OpenTavern")], capture_output=True, text=True)
    if "Entitlements" not in r.stdout or keep["application-identifier"] not in r.stdout: stop("the signature lacks the entitlements:\n" + r.stdout[-3000:])

    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    with zipfile.ZipFile(a.out, "w", allowZip64=True) as z:      # the game's files are compressed already
        for r_, _, fs in os.walk(os.path.join(work, "Payload")):
            for f in sorted(fs):
                p = os.path.join(r_, f)
                n = os.path.relpath(p, work).replace("\\", "/")
                i = zipfile.ZipInfo(n, (2020, 1, 1, 0, 0, 0))
                i.create_system = 3
                i.external_attr = (0o100755 if n.endswith("/OpenTavern") else 0o100644) << 16
                i.compress_type = zipfile.ZIP_STORED if f in ("tavern.pak", "tavern.rules", "brain.net") else zipfile.ZIP_DEFLATED
                with open(p, "rb") as s, z.open(i, "w", force_zip64=True) as d: shutil.copyfileobj(s, d, 1 << 22)
    print("%s: %d bytes" % (a.out, os.path.getsize(a.out)))


if __name__ == "__main__":
    main()
