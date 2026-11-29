import json, sys
s = [json.loads(l) for l in sys.stdin if l.strip()]
avg = lambda v: sum(v) / len(v)
speed = avg([x["machine"].get("speed", 0) for x in s])
w = avg([x["board"]["load"][0] for x in s])
e = avg([x["board"]["load"][1] for x in s])
print(f"{speed:.0f} {w:.1f} {e:.1f}")
