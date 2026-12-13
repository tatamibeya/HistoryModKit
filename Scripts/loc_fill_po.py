# Addendum 30 (maintainer): fill the kit's .po files (ja, zh-Hans, zh-Hant) from Plugins/HistoryModKit/Config/Localization/translations_*.tsv.
# Steps: UnrealEditor-Cmd History_Game.uproject -run=GatherText -config=Plugins/HistoryModKit/Config/Localization/HistoryModKit_Gather.ini
#        python Scripts/loc_fill_po.py
#        UnrealEditor-Cmd History_Game.uproject -run=GatherText -config=Plugins/HistoryModKit/Config/Localization/HistoryModKit_Compile.ini
# TSV: key (Namespace,Key) <tab> ja <tab> zh-Hans <tab> zh-Hant; "\n" written as backslash-n (as in .po).
import glob, io, os, re, sys

KIT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PLUGIN = os.path.join(KIT, "Plugins", "HistoryModKit")
CULTURES = ["ja", "zh-Hans", "zh-Hant"]

table = {}
for tsv in sorted(glob.glob(os.path.join(PLUGIN, "Config", "Localization", "translations_*.tsv"))):
    for i, line in enumerate(io.open(tsv, encoding="utf-8")):
        if i == 0 or not line.strip():
            continue
        cols = line.rstrip("\r\n").split("\t")
        if len(cols) < 4:
            print("short line %s:%d" % (tsv, i + 1))
            continue
        table[cols[0]] = dict(zip(CULTURES, cols[1:4]))


def esc(s):
    # TSV already uses \n; escape quotes only.
    return s.replace('"', '\\"').replace('\\\\"', '\\"')


ctx_re = re.compile(r'^msgctxt "(.*)"$')
missing_all = set()
for c in CULTURES:
    po = os.path.join(PLUGIN, "Content", "Localization", "HistoryModKit", c, "HistoryModKit.po")
    if not os.path.exists(po):
        print("no", po)
        continue
    lines = io.open(po, encoding="utf-8-sig").read().split("\n")
    out, ctx, filled, missing, skip = [], None, 0, [], False
    for ln in lines:
        if skip and ln.startswith('"'):
            continue  # continuation lines of a replaced msgstr
        skip = False
        m = ctx_re.match(ln)
        if m:
            ctx = m.group(1)
        if ln.startswith("msgstr ") and ctx is not None:
            tr = table.get(ctx)
            if tr and tr.get(c):
                ln = 'msgstr "%s"' % esc(tr[c])
                filled += 1
                skip = True
            else:
                missing.append(ctx)
            ctx = None
        out.append(ln)
    io.open(po, "w", encoding="utf-8").write("\n".join(out))
    missing_all.update(missing)
    print("%s: filled %d, missing %d" % (c, filled, len(missing)))
if missing_all:
    print("missing keys:", ", ".join(sorted(missing_all)))
