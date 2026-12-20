# Resumable trainer for Alembic's first-guess net (numpy only). Same PNET format/architecture as train_alembic_net.py.
#  stage A (pretrain on synthetic shards):   python3 train_alembic_net2.py A <workdir> <budget_s> <epochs> [hidden]
#  stage B (fine-tune on real labels):       python3 train_alembic_net2.py B <workdir> <out.pnet> <epochs> [lr]
# <workdir> holds data/train_*.bin, data/val.bin (rows: 842 features + 35 genes) and lab_train/*.bin (842 + 35 + dist + match).
import sys, os, glob, time, struct
import numpy as np
NF, NG = 842, 35
wd = sys.argv[2]
def load_syn(pat):
    a = np.concatenate([np.fromfile(f, dtype=np.float32).reshape(-1, NF + NG) for f in sorted(glob.glob(pat))])
    return a[:, :NF], a[:, NF:]
def load_real():
    r = np.array([np.fromfile(f, dtype=np.float32) for f in sorted(glob.glob(wd + '/lab_train/*.bin'))])
    return r[:, :NF], r[:, NF:NF + NG]
gw = np.ones(NG, np.float32)
for g in [10, 15, 16, 17, 7, 9, 26, 4, 5, 14]: gw[g] = 1.5
gw[25] = 0.0
def fwd(W, X):
    h1 = np.maximum(0, X @ W[0] + W[1]); h2 = np.maximum(0, h1 @ W[2] + W[3])
    return h1, h2, 1 / (1 + np.exp(-(h2 @ W[4] + W[5])))
def loss(W, X, Y): return float((((fwd(W, X)[2] - Y) ** 2) * gw).mean())
def adam_epoch(W, m, v, step, X, Y, lr, rng, bs=256):
    idx = rng.permutation(len(X)); tl = 0.0
    for k in range(0, len(idx), bs):
        b = idx[k:k + bs]; x = X[b]; y = Y[b]
        h1, h2, o = fwd(W, x)
        d = 2 * (o - y) * gw / len(b) * o * (1 - o)
        tl += float((((o - y) ** 2) * gw).mean()) * len(b)
        g2w = h2.T @ d; dh2 = (d @ W[4].T) * (h2 > 0)
        g1w = h1.T @ dh2; dh1 = (dh2 @ W[2].T) * (h1 > 0)
        gr = [x.T @ dh1, dh1.sum(0), g1w, dh2.sum(0), g2w, d.sum(0)]
        step += 1
        for i in range(6):
            g = gr[i] + (1e-5 * W[i] if W[i].ndim == 2 else 0)
            m[i] = 0.9 * m[i] + 0.1 * g; v[i] = 0.999 * v[i] + 0.001 * g * g
            W[i] -= lr * (m[i] / (1 - 0.9 ** step)) / (np.sqrt(v[i] / (1 - 0.999 ** step)) + 1e-8)
    return step, tl / len(X)
def save_pnet(path, W, mean, std):
    with open(path, 'wb') as f:
        f.write(b'PNET'); f.write(struct.pack('<ii', 3, NF)); f.write(mean.astype(np.float32).tobytes()); f.write(std.astype(np.float32).tobytes())
        for j in (0, 2, 4):
            f.write(struct.pack('<ii', W[j].shape[0], W[j].shape[1])); f.write(np.ascontiguousarray(W[j].T).astype(np.float32).tobytes()); f.write(W[j + 1].astype(np.float32).tobytes())
def lr_at(ep, epochs, base): return base * (1.0 if ep < 0.6 * epochs else 0.3 if ep < 0.85 * epochs else 0.09)

if sys.argv[1] == 'A':
    budget = float(sys.argv[3]); epochs = int(sys.argv[4]); H = int(sys.argv[5]) if len(sys.argv) > 5 else 384
    ck = wd + '/ckpt_A.npz'; t0 = time.time()
    Xtr, Ytr = load_syn(wd + '/data/train_*.bin'); Xva, Yva = load_syn(wd + '/data/val.bin')
    if os.path.exists(wd + '/norm.npz'): z = np.load(wd + '/norm.npz'); mean, std = z['mean'], z['std']
    else: mean = Xtr.mean(0); std = Xtr.std(0) + 1e-3; np.savez(wd + '/norm.npz', mean=mean, std=std)
    Xtr = (Xtr - mean) / std; Xva = (Xva - mean) / std
    rng = np.random.default_rng(1)
    if os.path.exists(ck):
        z = np.load(ck); W = [z['W%d' % i] for i in range(6)]; m = [z['m%d' % i] for i in range(6)]; v = [z['v%d' % i] for i in range(6)]; step = int(z['step']); ep0 = int(z['ep'])
    else:
        ini = lambda i, o: (rng.standard_normal((i, o)) * np.sqrt(2.0 / i)).astype(np.float32)
        W = [ini(NF, H), np.zeros(H, np.float32), ini(H, H), np.zeros(H, np.float32), ini(H, NG), np.zeros(NG, np.float32)]
        m = [np.zeros_like(p) for p in W]; v = [np.zeros_like(p) for p in W]; step = 0; ep0 = 0
    for ep in range(ep0, epochs):
        if time.time() - t0 > budget: break
        t1 = time.time(); step, tl = adam_epoch(W, m, v, step, Xtr, Ytr, lr_at(ep, epochs, 1e-3), np.random.default_rng(100 + ep))
        np.savez(ck, step=step, ep=ep + 1, **{'W%d' % i: W[i] for i in range(6)}, **{'m%d' % i: m[i] for i in range(6)}, **{'v%d' % i: v[i] for i in range(6)})
        print('A epoch %d/%d train %.4f val %.4f (%.0f s)' % (ep + 1, epochs, tl, loss(W, Xva, Yva), time.time() - t1), flush=True)
    base = float((((Ytr.mean(0) - Yva) ** 2) * gw).mean()); print('baseline(mean patch) val %.4f' % base)
else:
    out = sys.argv[3]; epochs = int(sys.argv[4]); lr = float(sys.argv[5]) if len(sys.argv) > 5 else 2e-4
    z = np.load(wd + '/ckpt_A.npz'); W0 = [z['W%d' % i] for i in range(6)]; n = np.load(wd + '/norm.npz'); mean, std = n['mean'], n['std']
    Xr, Yr = load_real(); Xr = (Xr - mean) / std
    Xs, Ys = load_syn(wd + '/data/train_1.bin'); Xs = (Xs[:20000] - mean) / std; Ys = Ys[:20000]
    dev = np.arange(len(Xr)) % 9 == 0   # ~11 % of real labels kept out to pick the epoch count
    def run(tr_mask, ep_n, seed):
        W = [p.copy() for p in W0]; m = [np.zeros_like(p) for p in W]; v = [np.zeros_like(p) for p in W]; step = 0; hist = []
        rng = np.random.default_rng(seed)
        for ep in range(ep_n):
            R = np.where(tr_mask)[0]; Rr = np.repeat(R, 4); S = rng.choice(len(Xs), len(Rr) * 2, replace=False)
            X = np.concatenate([Xr[Rr], Xs[S]]); Y = np.concatenate([Yr[Rr], Ys[S]])
            step, _ = adam_epoch(W, m, v, step, X, Y, lr * (0.3 if ep > 0.7 * ep_n else 1.0), rng, bs=64)
            hist.append(loss(W, Xr[dev], Yr[dev]) if dev.any() and not tr_mask[dev].any() else float('nan'))
        return W, hist
    W, hist = run(~dev, epochs, 5)
    print('dev loss (real, held out) before fine-tune %.4f' % loss(W0, Xr[dev], Yr[dev]))
    print('dev loss per epoch:', ' '.join('%.4f' % h for h in hist))
    best = int(np.argmin(hist)) + 1; print('best epoch', best)
    W, _ = run(np.ones(len(Xr), bool), best, 6)   # final: all real labels, chosen epoch count
    save_pnet(out, W, mean, std); print('saved', out, os.path.getsize(out), 'bytes')
