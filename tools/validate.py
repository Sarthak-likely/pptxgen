#!/usr/bin/env python3
import sys, zipfile, xml.etree.ElementTree as ET

ok = True
def check(cond, msg):
    global ok
    if not cond:
        ok = False
        print("  FAIL:", msg)

def local(tag):
    return tag.rsplit('}', 1)[-1]

NS_P = 'http://schemas.openxmlformats.org/presentationml/2006/main'
NS_R = 'http://schemas.openxmlformats.org/officeDocument/2006/relationships'
NS_A = 'http://schemas.openxmlformats.org/drawingml/2006/main'

def q(tag, ns): return '{%s}%s' % (ns, tag)

path = sys.argv[1] if len(sys.argv) > 1 else 'output.pptx'
z = zipfile.ZipFile(path)
names = z.namelist()
nsides = sum(1 for n in names if n.startswith('ppt/slides/slide') and n.endswith('.xml') and '/_rels/' not in n)

print("Archive entries (%d), slides=%d:" % (len(names), nsides))
for n in names: print("   ", n)

for n in names:
    check('\\' not in n, "backslash in entry: " + n)
required = ['[Content_Types].xml', '_rels/.rels',
            'ppt/presentation.xml', 'ppt/_rels/presentation.xml.rels',
            'ppt/slideLayouts/slideLayout1.xml', 'ppt/slideLayouts/_rels/slideLayout1.xml.rels',
            'ppt/slideMasters/slideMaster1.xml', 'ppt/slideMasters/_rels/slideMaster1.xml.rels',
            'ppt/theme/theme1.xml']
for i in range(1, nsides + 1):
    required += ['ppt/slides/slide%d.xml' % i, 'ppt/slides/_rels/slide%d.xml.rels' % i]
for r in required:
    check(r in names, "missing required entry: " + r)
check(nsides >= 2, "expected >=2 slides, got %d" % nsides)

bad = []
for n in names:
    if not (n.endswith('.xml') or n.endswith('.rels')): continue
    try:
        ET.fromstring(z.read(n).decode('utf-8'))
    except Exception as e:
        bad.append((n, str(e)))
check(not bad, "XML parse errors: %r" % bad)

root = ET.fromstring(z.read('_rels/.rels').decode())
for r in root:
    check(r.get('Type').endswith('/officeDocument'), "root rel type")
    check(r.get('Target') == 'ppt/presentation.xml', "root target")

pres = ET.fromstring(z.read('ppt/presentation.xml').decode())
presrels = ET.fromstring(z.read('ppt/_rels/presentation.xml.rels').decode())
rid_target = {r.get('Id'): r.get('Target') for r in presrels}
sldids = []
for sldid in pres.iter(q('sldId', NS_P)):
    sldids.append(int(sldid.get('id')))
    rid = sldid.get('{%s}id' % NS_R)
    check(rid in rid_target, "sldId references unknown rId")
    check(rid_target.get(rid) == 'slides/slide%d.xml' % len(sldids), "sldId rId target mismatch")
check(len(sldids) == nsides, "sldId count mismatch")
check(len(set(sldids)) == len(sldids), "duplicate sldId")
check(all(i >= 256 for i in sldids), "sldId < 256: %r" % sldids)
mids = [int(m.get('id')) for m in pres.iter(q('sldMasterId', NS_P))]
check(mids == [2147483648], "unexpected master ids: %r" % mids)

ct = ET.fromstring(z.read('[Content_Types].xml').decode())
defaults = {d.get('Extension').lower(): d.get('ContentType') for d in ct if local(d.tag) == 'Default'}
overrides = {o.get('PartName'): o.get('ContentType') for o in ct if local(o.tag) == 'Override'}
for n in names:
    ext = n.rsplit('.', 1)[-1].lower()
    check(('/' + n) in overrides or ext in defaults, "no content type for " + n)

emu_all = []
for si in range(1, nsides + 1):
    slide = ET.fromstring(z.read('ppt/slides/slide%d.xml' % si).decode())
    ids = [int(c.get('id')) for c in slide.iter(q('cNvPr', NS_P))]
    check(1 in ids, "slide%d missing group id 1" % si)
    check(len(ids) == len(set(ids)), "slide%d duplicate cNvPr ids" % si)
    check(ids[0] == 1, "slide%d first id should be 1 (group)" % si)
    for sppr in slide.iter(q('spPr', NS_P)):
        for coord in sppr.iter():
            if local(coord.tag) in ('off', 'ext'):
                for ax in ('x', 'y', 'cx', 'cy'):
                    v = coord.get(ax)
                    if v is not None:
                        emu_all.append(int(v))
    srels = ET.fromstring(z.read('ppt/slides/_rels/slide%d.xml.rels' % si).decode())
    t = [r.get('Target') for r in srels]
    check('../slideLayouts/slideLayout1.xml' in t, "slide%d missing layout rel: %r" % (si, t))
    for r in srels:
        if r.get('Type', '').endswith('/image'):
            tg = r.get('Target')
            check('ppt/' + tg[3:] in names, "image rel target missing: " + tg)
check(emu_all and all(v % 9525 == 0 for v in emu_all),
      "an EMU coordinate is not a whole-pixel multiple of 9525")

mrels = ET.fromstring(z.read('ppt/slideMasters/_rels/slideMaster1.xml.rels').decode())
check(sorted(r.get('Target') for r in mrels) == ['../slideLayouts/slideLayout1.xml', '../theme/theme1.xml'], "master rels targets")
lrels = ET.fromstring(z.read('ppt/slideLayouts/_rels/slideLayout1.xml.rels').decode())
check([r.get('Target') for r in lrels] == ['../slideMasters/slideMaster1.xml'], "layout rels target")
master = ET.fromstring(z.read('ppt/slideMasters/slideMaster1.xml').decode())
check([l.get('{%s}id' % NS_R) for l in master.iter(q('sldLayoutId', NS_P))] == ['rId2'], "master layout r:id")

# charts: every chart graphic-frame resolves, every chart rel resolves to xlsx
charts = [n for n in names if n.startswith('ppt/charts/chart') and n.endswith('.xml')]
for ci in charts:
    rels_name = 'ppt/charts/_rels/' + ci.split('/')[-1] + '.rels'
    check(rels_name in names, "missing chart rels: " + rels_name)
    rels = ET.fromstring(z.read(rels_name).decode())
    for r in rels:
        if r.get('Type', '').endswith('/package'):
            tg = r.get('Target')
            check('ppt/' + tg[3:] in names, "chart xlsx target missing: " + tg)

# feature coverage (informational)
all_bu = all_num = 0
all_geoms = set()
all_pics = 0
all_asvg = 0
for si in range(1, nsides + 1):
    slide = ET.fromstring(z.read('ppt/slides/slide%d.xml' % si).decode())
    all_bu += len(list(slide.iter(q('buChar', NS_A))))
    all_num += len(list(slide.iter(q('buAutoNum', NS_A))))
    for g in slide.iter(q('prstGeom', NS_A)):
        all_geoms.add(g.get('prst'))
    all_pics += len(list(slide.iter(q('pic', NS_P))))
    all_asvg += sum(1 for e in slide.iter() if local(e.tag) == 'svgBlip')
print("coverage: bullets=%d numbered=%d shapes=%r pics=%d svgFb=%d charts=%d"
      % (all_bu, all_num, all_geoms, all_pics, all_asvg, len(charts)))
if all_pics and all_asvg == 0:
    check(False, "pictures exist but no SVG fallback extension present")

print("\nRESULT:", "ALL CHECKS PASSED" if ok else "FAILURES PRESENT")
sys.exit(0 if ok else 1)
