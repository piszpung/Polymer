# Trains Alembic's first-guess network (numpy only): features (what a sound looks like) -> genes (how it was made).
# usage: python3 train.py train.bin val.bin out.pnet [epochs] [hidden]
import sys, struct, time
import numpy as np

NF, NG = 842, 35
def load(path):
    a = np.fromfile(path, dtype=np.float32)
    a = a.reshape(-1, NF + NG)
    return a[:, :NF].copy(), a[:, NF:].copy()

Xtr, Ytr = load(sys.argv[1]); Xva, Yva = load(sys.argv[2])
epochs = int(sys.argv[4]) if len(sys.argv) > 4 else 30
H = int(sys.argv[5]) if len(sys.argv) > 5 else 384
mean = Xtr.mean(0); std = Xtr.std(0) + 1e-3
Xtr = (Xtr - mean) / std; Xva = (Xva - mean) / std
rng = np.random.default_rng(1)

def init(i, o): return (rng.standard_normal((i, o)) * np.sqrt(2.0 / i)).astype(np.float32), np.zeros(o, np.float32)
W = [init(NF, H), init(H, H), init(H, NG)]
params = [p for wb in W for p in wb]
m = [np.zeros_like(p) for p in params]; v = [np.zeros_like(p) for p in params]

def forward(X):
    h1 = np.maximum(0, X @ W[0][0] + W[0][1])
    h2 = np.maximum(0, h1 @ W[1][0] + W[1][1])
    out = 1 / (1 + np.exp(-(h2 @ W[2][0] + W[2][1])))
    return h1, h2, out

# genes that matter more for the sound (envelope, filter, levels) weigh a bit more
gw = np.ones(NG, np.float32)
for g in [10, 15, 16, 17, 7, 9, 26, 4, 5, 14]: gw[g] = 1.5
gw[25] = 0.0   # fine tune is set to 0.5, not learnt

def val_loss():
    _, _, o = forward(Xva); return float((((o - Yva) ** 2) * gw).mean())

lr, bs, step = 1e-3, 256, 0
base = float((((Ytr.mean(0) - Yva) ** 2) * gw).mean())
print(f"baseline (always the average patch): {base:.4f}")
for ep in range(epochs):
    t0 = time.time(); idx = rng.permutation(len(Xtr)); tl = 0.0
    for k in range(0, len(idx), bs):
        b = idx[k:k + bs]; X = Xtr[b]; Y = Ytr[b]
        h1, h2, o = forward(X)
        d = 2 * (o - Y) * gw / len(b) * o * (1 - o)          # through the sigmoid
        tl += float((((o - Y) ** 2) * gw).mean()) * len(b)
        g2w = h2.T @ d; g2b = d.sum(0); dh2 = (d @ W[2][0].T) * (h2 > 0)
        g1w = h1.T @ dh2; g1b = dh2.sum(0); dh1 = (dh2 @ W[1][0].T) * (h1 > 0)
        g0w = X.T @ dh1; g0b = dh1.sum(0)
        grads = [g0w, g0b, g1w, g1b, g2w, g2b]
        step += 1
        for i, (p, g) in enumerate(zip(params, grads)):
            g = g + (1e-5 * p if p.ndim == 2 else 0)
            m[i] = 0.9 * m[i] + 0.1 * g; v[i] = 0.999 * v[i] + 0.001 * g * g
            mh = m[i] / (1 - 0.9 ** step); vh = v[i] / (1 - 0.999 ** step)
            p -= lr * mh / (np.sqrt(vh) + 1e-8)
    if ep in (int(epochs * 0.6), int(epochs * 0.85)): lr *= 0.3
    print(f"epoch {ep+1:2d}  train {tl/len(Xtr):.4f}  val {val_loss():.4f}  ({time.time()-t0:.0f} s)", flush=True)

with open(sys.argv[3], "wb") as f:
    f.write(b"PNET"); f.write(struct.pack("<i", 3)); f.write(struct.pack("<i", NF))
    f.write(mean.astype(np.float32).tobytes()); f.write(std.astype(np.float32).tobytes())
    for (w, b) in W:
        f.write(struct.pack("<ii", w.shape[0], w.shape[1]))
        f.write(np.ascontiguousarray(w.T).astype(np.float32).tobytes())   # [out][in]
        f.write(b.astype(np.float32).tobytes())
# per-gene error on the validation set (how well each gene can be read off the sound)
_, _, o = forward(Xva)
err = np.abs(o - Yva).mean(0)
names = ["osc1","osc2","ratio2","detune2","mix","fm","fmdec","noise","ntone","sub","cut","reso","fenv","fdec","fmode","att","dec","sus","rel","penv","pdec","lrate","ldepth","drive","width","fine","string","sdecay","stone","hp","osc3","ratio3","formant","vowel","ndecay"]
print("mean abs error per gene (random guess ~0.33):")
print("  ".join(f"{n} {e:.2f}" for n, e in zip(names, err)))
