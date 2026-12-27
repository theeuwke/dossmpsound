"""Passes if a WAV file holds N tones (default 1) of 440 Hz, each at least 1 s long, without clicks.
The last L tones (third argument, default 0) need only the pitch: an MT-32 plays no sine.
A click is a spike in the error of a sine predictor, inside the tone minus its attack and release."""
import math, struct, sys, wave

w = wave.open(sys.argv[1])
want = int(sys.argv[2]) if len(sys.argv) > 2 else 1
loose = int(sys.argv[3]) if len(sys.argv) > 3 else 0
rate, ch, n = w.getframerate(), w.getnchannels(), w.getnframes()
x = struct.unpack('<%dh' % (n * ch), w.readframes(n))[::ch]
h = rate // 100                                         # 10 ms windows
loud = [max(map(abs, x[i:i + h])) > 500 for i in range(0, n - h, h)] + [False]
segs, start = [], None
for j, v in enumerate(loud):
    if v and start is None:
        start = j
    elif not v and start is not None:
        if j - start >= 100:
            segs.append((start * h, j * h))
        start = None
k = 2 * math.cos(2 * math.pi * 440 / rate)
good = 0
for t, (a, b) in enumerate(segs):
    s = x[a:b]
    rms = math.sqrt(sum(v * v for v in s) / len(s))
    m = s[rate // 4:-rate // 2]                         # pitch from the middle: an MT-32 reverb tail adds crossings
    freq = sum(1 for p, q in zip(m, m[1:]) if p < 0 <= q) * rate / len(m)
    clicks = sum(1 for i in range(a + rate // 20, b - rate // 20) if abs(x[i + 1] - k * x[i] + x[i - 1]) > rms / 14)
    ok = abs(freq - 440) < 10 and (clicks == 0 or t >= len(segs) - loose)
    good += ok
    print(f"tone at {a / rate:.2f} s: {(b - a) / rate:.2f} s, rms {rms:.0f}, {freq:.0f} Hz, {clicks} clicks" + ("" if ok else "  <- bad"))
ok = good == want == len(segs)
print(f"wav: {n / rate:.1f} s at {rate} Hz; {good} good tones of {want}\n" + ("PASS" if ok else "FAIL"))
sys.exit(0 if ok else 1)
