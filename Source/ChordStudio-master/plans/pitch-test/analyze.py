import json, pathlib, statistics
p=pathlib.Path(r"C:\Users\Asus\Desktop\Plugins\ChordStudio-master\plans\pitch-test\results.json")
d=json.loads(p.read_text(encoding="utf-8"))
rows=[r for r in d["results"] if "cents_err" in r]
print("rows", len(rows))
by={}
for r in rows:
    by.setdefault(r["method"], []).append(r)
for m, lst in sorted(by.items()):
    ces=[abs(x["cents_err"]) for x in lst if x["cents_err"] is not None]
    thds=[x["thd_db"] for x in lst if x["thd_db"] is not None]
    warns=sum(len(x["sfx_warnings"]) for x in lst)
    ok=sum(1 for x in lst if x["sfx_ok"])
    durs=[x["duration_ratio"] for x in lst if x["duration_ratio"] is not None]
    cpus=[x["cpu_ms"] for x in lst if x["cpu_ms"]]
    print(m, "n=%d median_abs_cent=%.2f max=%.2f THDmed=%.1f sfx_ok=%d/%d warns=%d dur_med=%.3f cpu_med=%.0fms" % (
        len(lst), statistics.median(ces), max(ces), statistics.median(thds), ok, len(lst), warns, statistics.median(durs), statistics.median(cpus)))
for tone in ["sine440","saw220","pianoC4","vocal220"]:
    print("---", tone)
    for m in sorted(set(x["method"] for x in rows)):
        lst=[x for x in rows if x["tone"]==tone and x["method"]==m]
        if not lst: continue
        ces=[abs(x["cents_err"]) for x in lst if x["cents_err"] is not None]
        thds=[x["thd_db"] for x in lst if x["thd_db"] is not None]
        print(m, "med_abs_cent=%.2f THD=%.1f sfx_ok=%d/%d" % (statistics.median(ces), statistics.median(thds), sum(x["sfx_ok"] for x in lst), len(lst)))
