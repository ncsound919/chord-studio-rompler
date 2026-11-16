import json, pathlib
p=pathlib.Path(r"C:\Users\Asus\Desktop\Plugins\ChordStudio-master\plans\pitch-test\results.json")
d=json.loads(p.read_text(encoding="utf-8"))
rows=[r for r in d["results"] if "cents_err" in r]
# vocal tone analysis
for r in rows:
    if r["tone"]=="vocal220" and r["method"]=="D_librosa_phasevoc" and r["shift"]=="+7st":
        print(r)
# check THD -3 for saw is suspicious - harmonic THD measures harmonics 2-5 which for saw is huge. Need different THD metric.
# Check duration ratio correctness: for phasevoc should be 1.0, resample should be 1/ratio
for r in rows:
    if r["tone"]=="sine440" and r["shift"]=="+7st":
        print(r["method"], r["duration_ratio"], r["cents_err"], r["thd_db"], r["sfx_warnings"])
# Check warnings distribution
from collections import Counter
c=Counter()
for r in rows:
    for w in r["sfx_warnings"]:
        c[w]+=1
print(c)
# median cpu per shift
import statistics
for m in ["A_varispeed_hermite","B_soxr_resample","C_resample_poly","D_librosa_phasevoc","E_naive_linear"]:
    lst=[x for x in rows if x["method"]==m]
    print(m, "flatness med", statistics.median([x["flatness"] for x in lst]), "bandwidth med", statistics.median([x["bandwidth_hz"] for x in lst]), "noise med", statistics.median([x["noise_floor_dbfs"] for x in lst]))
