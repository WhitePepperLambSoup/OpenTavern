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
        if kind == "effect" and D.e["effect"][i][0].tag == "CEffectLaunchMissile":           # the ammunition the defaults name: ##id##Weapon
            todo.append(("unit", fill(D.val("effect", i, "AmmoUnit"), id=i)))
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


def casts(D, net, actor):
    """(ability, stage, unit type, animation) of the moves a unit makes when it prepares, casts or channels an ability:
    the actor's "Abil.X.SourceCastStart" and the like that send AnimPlay or AnimBracketStart. Animation: spell, attack, birth or work."""
    out, seen = [], set()
    wearers = collections.defaultdict(list)                                     # actor -> the unit types that look like it
    for u, a in actor.items(): wearers[a].append(u)
    for i, l in D.e["actor"].items():
        if l[0].get("default") == "1" or not l[0].tag.startswith("CActorUnit") or i not in wearers: continue
        who = next((x.get("unitName") for x in reversed(l) if x.get("unitName")), None) or i
        for x in D.chain("actor", i):
            for on in x.findall("On"):
                terms = [t.strip() for t in fill(on.get("Terms", ""), id=i, unitName=who).split(";")]
                m = re.match(r"Abil\.(\w+)\.Source(Prep|Cast|Channel)Start$", terms[0])
                send = fill(on.get("Send", ""), id=i, unitName=who).split()
                if not m or m.group(1) not in net["abil"] or len(send) < 2 or send[0] not in ("AnimPlay", "AnimBracketStart") or on.get("Target"): continue
                if any(t and not re.match(PLAIN, t) for t in terms[1:]): continue
                props = send[2] if len(send) > 2 else send[1]
                if send[0] == "AnimBracketStart" and len(send) > 3: props = send[3]          # name, start, then the part that holds
                words = set(props.replace(",", " ").split())
                tag = "attack" if "Attack" in words else "birth" if "Birth" in words else "work" if "Work" in words else \
                      "spell" if "Spell" in words or words <= {"A", "B", "C", "D", "E", "01", "02", "03", "Start", "End", "Fast", "Slow"} else ""
                if not tag: continue
                for u in wearers[i]:
                    row = (m.group(1), m.group(2), u, tag)
                    if row not in seen: seen.add(row); out.append(row)
    return out


def tint(send):
    """(r, g, b, fade in s) of "SetTintColor {r,g,b strength} fade ..." or "SetTintColor r,g,b fade ...", or None."""
    m = re.match(r"SetTintColor\s+(?:\{\s*([\d.]+),([\d.]+),([\d.]+)\s+([-\d.]+)\s*\}|([\d.]+),([\d.]+),([\d.]+))\s*([\d.]+)?", send or "")
    if not m: return None
    c = [float(v) for v in (m.group(1, 2, 3) if m.group(1) else m.group(5, 6, 7))]
    k = float(m.group(4)) if m.group(1) else 1.0
    return tuple(round(v / 255 * k, 4) for v in c) + (float(m.group(8) or 0),)


def tints(D, net, unitOf):
    """(behaviour, only this unit type, r, g, b, fade) of every colour a behaviour gives the unit that has it."""
    out, seen = [], set()
    def made(i):                                                                # the colour an actor gives its unit when it is created
        for x in D.chain("actor", i) if i in D.e["actor"] else ():
            for on in x.findall("On"):
                if on.get("Terms", "").strip(" ;") == "ActorCreation" and on.get("Target") == "_Unit" and tint(on.get("Send")): return tint(on.get("Send"))
        return None
    for i, l in D.e["actor"].items():
        if l[0].get("default") == "1": continue
        who = unitOf.get(i, "")
        if l[0].tag.startswith("CActorUnit") and not who: continue
        for x in D.chain("actor", i):
            for on in x.findall("On"):
                terms = [t.strip() for t in fill(on.get("Terms", ""), id=i, unitName=who or i).split(";")]
                m = re.match(r"Behavior\.(\w+)\.On$", terms[0])
                if not m or m.group(1) not in net["behavior"] or any(t and not re.match(PLAIN, t) for t in terms[1:]): continue
                send = on.get("Send", "")
                if tint(send) and (on.get("Target") == "_Unit" or (who and not on.get("Target"))): c = tint(send)
                elif send.split()[:1] == ["Create"] and not on.get("Target"): c = made(send.split()[1] if len(send.split()) > 1 else i)
                else: continue
                row = (m.group(1), who) + c if c and min(c[:3]) >= 0 else None
                if row and row[:2] not in seen: seen.add(row[:2]); out.append(row)
    return out


def shields(D, effects):
    """How shields light up when they take a blow: ([(kind, look actor, ripple actor, smallest radius, largest radius, blow of the smallest ripple, of the largest)], {effect: kind}).
    Kinds: F turned towards the blow, H the same without a ripple, A all around. Attack actors say which for the blows they show."""
    imp = next((i for i, l in D.e["actor"].items() if l[0].tag == "CActorShieldImpact" and l[0].get("default") != "1"), None)
    if not imp: return [], {}
    looks = []
    for k, field in (("F", "VisualDirectionalFacer"), ("H", "VisualDirectionalHeader"), ("A", "VisualDirectionless")):
        v = D.val("actor", imp, field)
        if v in D.e["actor"]: looks.append((k, v, D.val("actor", v, "Ripple") or "-") + tuple(float(D.val("actor", v, f) or 0) for f in ("RadiusMin", "RadiusMax", "ScaleDamageMin", "ScaleDamageMax")))
    out = {}
    for i, l in D.e["actor"].items():
        if l[0].tag != "CActorAction" or l[0].get("default") == "1": continue
        chain = D.chain("actor", i)
        att = {}
        for x in chain:
            for a, b in x.attrib.items():
                if a not in ("id", "parent", "default") and b: att.setdefault(a, b)
        kind = {"": "F", "Header": "H", "Full": "A"}.get(D.val("actor", i, "ShieldFlashType"))
        if not kind: continue
        hits = [fill(att.get("effectAttack", ""), id=i, **att)]               # an attack that strikes at once is its own impact
        for x in chain:
            for on in x.findall("On"):
                if on.get("Send") not in ("ActionImpact", "ActionDamage"): continue
                m = re.match(r"Effect\.(\w+)\.Start$", fill(on.get("Terms", ""), id=i, **att).split(";")[0].strip())
                if m: hits.append(m.group(1))
        for e in hits:
            if e in effects: out.setdefault(e, kind)
            for d in below(D, e):                                               # the blows further down the tree
                if d in effects: out.setdefault(d, kind)
    return looks, out


def below(D, e, depth=4):
    """The damage effects in the tree under effect e."""
    out, todo, seen = [], [(e, 0)], set()
    while todo:
        i, n = todo.pop()
        if i in seen or i not in D.e["effect"]: continue
        seen.add(i)
        if i != e and D.e["effect"][i][0].tag == "CEffectDamage": out.append(i)
        if n >= depth: continue
        for x in D.e["effect"][i]:
            for c in x.iter():
                for v in c.attrib.values():
                    if v in D.e["effect"] and v != i: todo.append((v, n + 1))
    return out


def trails(D, missile, units):
    """(missile unit, beam actor) of beams that run from a missile in flight to what it flies at."""
    out = []
    for u in sorted(units):
        a = missile.get(u)
        if not a: continue
        for x in D.chain("actor", a):
            for on in x.findall("On"):
                s = (on.get("Send") or "").split()
                if len(s) == 2 and s[0] == "Create" and on.get("Terms", "").split(";")[0].strip() in ("MotionPhaseStart", "UnitBirth", "ActorCreation") and s[1] in D.e["actor"] \
                        and D.e["actor"][s[1]][0].tag.startswith("CActorBeam") and (u, s[1]) not in out:
                    host = next((h.get("Subject") for y in D.chain("actor", s[1]) for h in y.findall("HostLaunch") if h.get("Subject")), "")
                    if host == "_Missile": out.append((u, s[1]))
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
