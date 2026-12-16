"""Sounds, attack and death effects for pack.py: what the map's units can cause, followed through the game data."""
import collections
import concurrent.futures
import hashlib
import os
import re
import struct
import subprocess
import threading

KINDS = ("effect", "weapon", "behavior", "abil", "unit")


def reach(D, src, units):
    """Every effect, weapon, behaviour, ability and unit the map's units can bring into play."""
    seen = {k: set() for k in KINDS}
    todo = [("unit", u) for u in units] + [(k, s) for s in set(re.findall(r'"([A-Za-z][\w@/]+)"', src)) for k in ("effect", "behavior") if s in D.e[k]]
    while todo:
        kind, i = todo.pop()
        if i in seen[kind] or i not in D.e[kind]: continue
        seen[kind].add(i)
        for x in D.e[kind][i] + [p for p in D.chain(kind, i) if p.get("id") and p.get("id") != i][:6]:
            for c in x.iter():
                for v in c.attrib.values():
                    if not v or len(v) < 3 or v[0].isdigit(): continue
                    for k in ("effect", "weapon", "behavior"):
                        if v in D.e[k]: todo.append((k, v))
                    if kind == "unit" and c.tag == "AbilArray" and v in D.e["abil"]: todo.append(("abil", v))
                    if kind in ("effect", "behavior") and v in D.e["unit"] and c.tag in ("AmmoUnit", "SpawnUnit", "Unit", "Dummy"): todo.append(("unit", v))
    return seen


def fill(t, **k):
    for a, b in k.items(): t = t.replace("##%s##" % a, b)
    return t


def actions(D, effects):
    """Effect -> what it looks and sounds like where it starts and where it lands."""
    out = collections.defaultdict(lambda: ["", "", "", ""])                    # launch sound, launch model, impact sound, impact model
    for i, l in D.e["actor"].items():
        if l[0].tag != "CActorAction" or l[0].get("default") == "1": continue
        att = {k: next((x.get(k) for x in reversed(l) if x.get(k)), "") for k in ("effectAttack", "effectLaunch", "effectImpact")}
        for x in D.chain("actor", i):
            for k in att: att[k] = att[k] or (x.get(k) or "")
        att = {k: fill(v, id=i, **{a: b for a, b in att.items() if a != k}) for k, v in att.items()}
        if not (set(att.values()) & effects): continue
        def asset(tag, what, index=None):
            for x in D.chain("actor", i):
                for c in x.findall(tag):
                    if index is not None and c.get("index", "None") != index: continue
                    v = c.get(what) or (c.find(what).get("value") if c.find(what) is not None else None)
                    if v: return fill(v, id=i, **att)
            return ""
        launch = asset("LaunchAssets", "Sound"), asset("LaunchAssets", "Model") or D.val("actor", i, "LaunchModel")
        hit = asset("ImpactMap", "Sound", "None") or asset("ImpactMap", "Sound"), asset("ImpactMap", "Model", "None") or asset("ImpactMap", "Model")
        for k, at, v in ((("effectLaunch" if att["effectLaunch"] in effects else "effectAttack"), 0, launch), (("effectImpact" if att["effectImpact"] in effects else "effectAttack"), 2, hit)):
            e = out[att[k]] if att[k] in effects else None
            if e is not None and not e[at] and not e[at + 1]: e[at:at + 2] = v
    return out


PLAIN = r"(ValidateUnit (NotDead|IsNotConstructing|IsNotFlying)|ValidateUnitType Not\w+|ValidatePlayer NoDarkProtoss|!Option Model Low|!Validate\w+ \w+)$"      # conditions that ordinarily hold


def size(D, i):
    """How actor i is sized and where it sits: (size, times the wearer's width, inherits, place, shown once)."""
    c = list(D.chain("actor", i))
    own = next((o.get("Send").split()[1] for x in c for o in x.findall("On") if o.get("Terms", "").strip(" ;") == "ActorCreation" and not o.get("Target") and (o.get("Send") or "").startswith("SetScale ")), "1")
    own = [abs(float(v)) for v in own.split(",")]
    mod = D.val("actor", i, "Model", "##id##").replace("##id##", i)
    fit = float(D.val("actor", i, "AutoScaleFactor") or 0) / float(D.val("model", mod, "RadiusLoose") or 1)
    has = lambda n: next((y.get("value") == "1" for x in c for y in x.findall("Inherits") if y.get("index") == n), False)
    ops = next((y.get("Ops") for x in c for y in x.findall("HostSiteOps") if y.get("Ops")), "")
    at = next((b for a, b in (("Overhead", "o"), ("Center", "c"), ("Head", "h"), ("Weapon", "w"), ("Target", "c"), ("RandomDamage", "c"), ("Shadow", "g")) if a in ops), "-")
    return round((own[0] * own[1]) ** .5 if len(own) > 1 else own[0], 4), round(fit, 4), has("Scale") + 2 * has("BaseModelScale"), at, int(any(x.get("id") == "ModelAnimationStyleOneShot" for x in c))


def links(D, net, unitOf):
    """(kind, name, event, place, only this unit type, sound, model, size...) for everything that appears when a behaviour, effect or ability starts or ends."""
    out, seen = [], set()
    def show(i):                                                                # what creating actor i means
        if i not in D.e["actor"]: return None
        tag = D.e["actor"][i][0].tag
        if tag.startswith("CActorSound"): return D.val("actor", i, "Sound", i).replace("##id##", i), "", (1, 0, 0, "-", 0)
        if tag.startswith("CActorModel") and "Material" not in tag: return "", D.val("actor", i, "Model", "##id##").replace("##id##", i), size(D, i)
        return None
    for i, l in D.e["actor"].items():
        if l[0].get("default") == "1": continue
        who = unitOf.get(i, "")
        if l[0].tag.startswith("CActorUnit") and not who: continue
        for x in D.chain("actor", i):
            for on in x.findall("On"):
                terms = [t.strip() for t in fill(on.get("Terms", ""), id=i, unitName=who or i).split(";")]
                m = re.match(r"(Behavior|Effect|Abil)\.(\w+)\.(On|Off|Start|Stop|Impact|TargetStart|(?:Source|Target)(?:Prep|Cast|Channel)Start)$", terms[0])
                send = fill(on.get("Send", ""), id=i, unitName=who or i).split()
                if not m or not send or send[0] != "Create" or m.group(2) not in net[m.group(1).lower()]: continue
                rest = [t for t in terms[1:] if t and not t.startswith("At ") and not t.startswith("FromEffectTreeDescendant") and not re.match(PLAIN, t)]
                if (m.group(1) == "Abil") != m.group(3).startswith(("Source", "Target")) and m.group(3) != "TargetStart": continue
                if rest: continue                                               # depends on more than this engine keeps track of
                got = show(send[1] if len(send) > 1 else i)
                if not got or (got[0] and got[0] not in D.e["sound"]): continue
                at = next((t[3:].strip() for t in terms[1:] if t.startswith("At ")), "Effect")
                event = m.group(3)
                if m.group(1) == "Abil": at, event = event[:6], event[6:-5]
                elif event in ("Impact", "TargetStart"):
                    if event == "TargetStart": got = (*got[:2], (*got[2][:4], 2))                  # stays as long as the effect keeps working on the same target
                    at, event = "Target" if at == "Effect" else at, "Start"
                row = (m.group(1)[0], m.group(2), event, at[:1], who, *got)
                if row not in seen: seen.add(row); out.append(row)
    return out


def beams(D, effects):
    """(effect, style, model) of every beam: o = flashes once, c = stays while the effect lasts, s = follows the effect while it repeats."""
    out = {}
    def put(e, b):
        if e not in effects or b not in D.e["actor"] or not D.e["actor"][b][0].tag.startswith("CActorBeam"): return
        mod = D.val("actor", b, "Model", "##id##").replace("##id##", b)
        lasting = any(x.get("id") == "BeamSimpleAnimationStyleContinuous" for x in D.chain("actor", b)) or not any(x.get("id") == "BeamSimpleAnimationStyleOneShot" for x in D.chain("actor", b))
        out.setdefault((e, b), (e, "c" if D.e["effect"][e][0].tag == "CEffectCreatePersistent" else "s" if lasting else "o", mod))
    def born(i):
        for x in D.chain("actor", i):
            for on in x.findall("On"):
                terms = [t.strip() for t in fill(on.get("Terms", ""), id=i).split(";")]
                m = re.match(r"Effect\.(\w+)\.(Start|TargetStart|Impact)$", terms[0])
                if m and (on.get("Send") or "").split() == ["Create"] and all(not t or t.startswith(("At ", "FromEffectTreeDescendant")) for t in terms[1:]): yield m.group(1)
    for i, l in D.e["actor"].items():
        if l[0].get("default") == "1": continue
        if l[0].tag == "CActorAction":
            att = {k: next((x.get(k) for x in reversed(l) if x.get(k)), "") for k in ("effectAttack", "effectLaunch", "effectImpact")}
            for x in D.chain("actor", i):
                for k in att: att[k] = att[k] or (x.get(k) or "")
            att = {k: fill(v, id=i, **{a: b for a, b in att.items() if a != k}) for k, v in att.items()}
            b = fill(D.val("actor", i, "Beam", "##id##Beam"), id=i, **att)
            for e in {att["effectAttack"] if att["effectAttack"] in effects else att["effectLaunch"], *born(i)}: put(e, b)
        elif l[0].tag.startswith("CActorBeam"):
            for e in born(i): put(e, i)
    return sorted(out.values())


def deaths(D, unit, actor):
    """(sound, voice, model) of an ordinary death."""
    r = {"SoundLink": "", "VoiceLink": "", "ModelLink": ""}
    for k in r:
        for x in D.chain("actor", actor):
            v = next((c.get(k) or (c.find(k).get("value") if c.find(k) is not None else None) for c in x.findall("DeathArray") if c.get("index") == "Normal"), None)
            if v is not None: r[k] = fill(v, unitName=unit, id=actor); break
    return r["SoundLink"], r["VoiceLink"], r["ModelLink"]


def convert(job):
    """One sound file to IMA ADPCM: small, and decoding costs next to nothing."""
    data, stereo, cache = job
    name = os.path.join(cache, hashlib.md5(data).hexdigest() + ("s" if stereo else "m") + ".snd")
    if not os.path.exists(name):
        tmp = "%s.%d.wav" % (name, threading.get_ident())                       # the same recording can be listed under two names
        p = subprocess.run(["ffmpeg", "-v", "error", "-i", "pipe:0", "-ac", "2" if stereo else "1", "-ar", "32000", "-c:a", "adpcm_ima_wav", "-f", "wav", tmp, "-y"], input=data, capture_output=True, creationflags=0x08000000 if os.name == "nt" else 0)
        if p.returncode or not os.path.exists(tmp): return None
        with open(tmp, "rb") as f: d = f.read()
        at, fmt, body = 12, None, None
        while at + 8 <= len(d):
            tag, n = d[at:at + 4], struct.unpack_from("<I", d, at + 4)[0]
            if tag == b"fmt ": fmt = d[at + 8:at + 8 + n]
            if tag == b"data": body = d[at + 8:at + 8 + min(n, len(d) - at - 8)]
            at += 8 + n + (n & 1)
        _, ch, rate, _, block, _ = struct.unpack_from("<HHIIHH", fmt)
        per = struct.unpack_from("<H", fmt, 18)[0] if len(fmt) >= 20 else (block - 4 * ch) * 2 // ch + 1
        with open(name, "wb") as f: f.write(struct.pack("<4s5I", b"SND1", ch, rate, block, per, len(body)) + body)
        os.remove(tmp)
    return open(name, "rb").read()


def sounds(D, want, music, files, store, work):
    """Pack the sound entries in want (id -> most variations) and the soundtracks; returns a report."""
    tail = collections.defaultdict(list)
    for n in store.names:
        if n.endswith((".wav", ".ogg")): tail[n.rsplit("/", 1)[-1]].append(n)
    local = {}
    for r, _, fs in sorted(os.walk(work), key=lambda x: 0 if "zhcn.sc2" in x[0].lower() else 1):
        if r.endswith("audio"): continue
        for f in fs:
            if f.lower().endswith((".wav", ".ogg", ".mp3")): local.setdefault(f.lower(), os.path.join(r, f))
    rank = lambda n: (0 if "zhcn" in n else 1 if "base.sc2data" in n or "base.sc2assets" in n else 2 if "enus" in n else 3, len(n))
    def fetch(f):
        if f in local: return open(local[f], "rb").read()
        for g in (f, f[:-4] + (".wav" if f.endswith(".ogg") else ".ogg")):     # the data often names the .wav that the game ships as .ogg
            for n in sorted(tail.get(g, []), key=rank):
                try: return store.read(n)
                except Exception: continue
        return None
    def named(i, x, c):
        """The file of one asset: written out, or made from the parent's template."""
        f = c.get("File") or (c.find("File").get("value") if c.find("File") is not None else "") or ""
        k = (c.get("TemplateParam") or "").split(",")
        if f or not k[0]: return f
        t = next((y.find("AssetArrayTemplate/File").get("value") for y in D.chain("sound", i) if y.find("AssetArrayTemplate/File") is not None), "")
        return t.replace("^TemplateParam1^", k[0]).replace("^TemplateParam2^", k[-1])
    tracks, rows, jobs, names, lost = [], [], {}, {}, []
    for t in music:
        ids = []
        for x in D.chain("soundtrack", t):
            for c in x.findall("CueArray"):
                for m in c.findall("MasterLayer"):
                    s = fill(m.get("Sound") or "", id=t)
                    if s in D.e["sound"]: ids.append(s)
            if ids: break
        for s in ids: want[s] = max(want.get(s, 0), 99)
        tracks.append(t + "\t" + " ".join(ids))
    song = {s for l in tracks for s in l.split("\t")[1].split()}
    for s in ("UI_DropdownSelect", "UI_DropdownClose", "UI_DropdownListSelect"): want.setdefault(s, 8)        # the game's own lists
    for i, most in sorted(want.items()):
        if i not in D.e["sound"]: continue
        fs = []
        for x in D.chain("sound", i):
            l = [named(i, x, c) for c in x.findall("AssetArray")]
            if any(l): fs = [fill(f, id=i).replace("\\", "/").lower() for f in l if f]; break
        fs = list(dict.fromkeys(f.rsplit("/", 1)[-1] for f in fs))
        got = []
        for f in fs:
            if len(got) >= most: break
            key = (f, i in song)
            if key not in jobs:
                d = fetch(f)
                if d is None: jobs[key] = None; lost.append(f); print("no file for sound %s: %s" % (i, f))
                else: jobs[key] = (d, i in song, os.path.join(work, "audio"))
            if jobs[key]: got.append(key)
        if not got: print("no sound at all: %s %s" % (i, fs))
        pair = lambda n: (D.val("sound", i, n) or "0,0").split(",")
        v, p = pair("Volume"), pair("Pitch")
        if got: rows.append((i, D.val("sound", i, "Category", ""), v[0], v[-1], p[0], p[-1], D.val("sound", i, "LoopCount", "1"), got))
    os.makedirs(os.path.join(work, "audio"), exist_ok=True)
    live = [(k, j) for k, j in jobs.items() if j]
    with concurrent.futures.ThreadPoolExecutor(12) as ex:
        for (k, _), r in zip(live, ex.map(convert, [j for _, j in live])):
            if r: names[k] = "a/" + k[0] + ("~" if k[1] else ""); files[names[k]] = r
            else: lost.append(k[0])
    files["sounds.tsv"] = "\n".join("\t".join([*r[:7], " ".join(names[k] for k in r[7] if k in names)]) for r in rows).encode()
    files["music.tsv"] = "\n".join(tracks).encode()
    return "sounds %d with %d files, soundtracks %d, files not found %d: %s" % (len(rows), len(names), len(tracks), len(lost), " ".join(lost[:12]))
