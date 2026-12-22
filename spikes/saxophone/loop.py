"""The reed's loop with crossfaded fingerings (reed.c), and the play around it as proto/brass/sim.play has it
(throwaway spike): 4x the rate, the radiation through each fingering's whole transfer, back down to 44.1 kHz."""
import ctypes
import os
import subprocess

import numpy as np
from scipy.signal import butter, resample_poly, sosfilt

import cbore  # noqa: F401 (puts proto/brass on the path)
import sim

HERE = os.path.dirname(os.path.abspath(__file__))
SR = sim.SR
FADE = 0.01  # s: a fingering change, as the radiation's crossfade
NOISE_LP = 500.0  # Hz
NOISE_EQ = []  # [(Hz, dB)]: the breath's shape, interpolated over log frequency, flat beyond the ends (noise.json)
RAD_EQ = {}  # midi -> [(Hz, dB)]: the fingering's radiation corrected over log frequency, flat beyond the ends
REED2 = None  # (frequency re the first, Q, compliance re the first): the reed's second mode, or none
SOFT = 0.0  # m: the reed's closing rounded over about this much of its travel (reed.c's soft)
CARRY = True  # a fingering fading in takes the sounding one's vibration (reed.c)
_LIB = None


def lib():
    global _LIB
    if _LIB is None:
        src, so = os.path.join(HERE, "reed.c"), os.path.join(HERE, "_reed.so")
        if not os.path.exists(so) or os.path.getmtime(so) < os.path.getmtime(src):
            tmp = f"{so}.{os.getpid()}"
            subprocess.run(["cc", "-O2", "-shared", "-fPIC", "-o", tmp, src, "-lm"], check=True)
            os.replace(tmp, so)
        L = ctypes.CDLL(so)
        D = np.ctypeslib.ndpointer(np.float64, flags="C")
        Iv = np.ctypeslib.ndpointer(np.int32, flags="C")
        L.simulate_x.argtypes = [ctypes.c_int, ctypes.c_double, D, D, D, ctypes.c_int, D, D, D, D, Iv, Iv, D, D, D, D,
                                 ctypes.c_int, D, D, D, D, D, ctypes.c_double, ctypes.c_double,
                                 ctypes.c_double, D, ctypes.c_int, D, D]
        L.simulate_x.restype = None
        _LIB = L
    return _LIB


def weights(seg, nseg, n):
    """Per sample the fingerings' weights: each one's indicator under a centered moving average of n samples."""
    W = np.zeros((len(seg), nseg))
    for s in range(nseg):
        ind = (seg == s).astype(float)
        if n > 1:
            c = np.concatenate([[0.0], np.cumsum(ind)])
            lo = np.clip(np.arange(len(seg)) - n // 2, 0, len(seg))
            hi = np.clip(lo + n, 0, len(seg))
            ind = (c[hi] - c[lo]) / n
        W[:, s] = ind
    return W / np.maximum(W.sum(axis=1, keepdims=True), 1e-12)


def reed_modes(q):
    """nlip and its lratio, lq, lsign, lcomp for reed.c: the first mode, and REED2's when set."""
    f64 = lambda a: np.ascontiguousarray(a, float)
    if REED2 is None:
        return 1, f64([1.0]), f64([q]), f64([-1.0]), f64([1.0])
    r2, q2, c2 = REED2
    return 2, f64([1.0, r2]), f64([q, q2]), f64([-1.0, -1.0]), f64([1.0, c2])


def simulate(notes, seg, pm, fr, mu, width, y0, q, kick=None, tongue=None, breath=0.0, burst=None, seed=1, sr=SR):
    N = len(pm)
    coeffs = [sim.modal_coeffs(n.modes, 1 / sr) for n in notes]
    E = np.concatenate([c[0] for c in coeffs])
    rT = np.concatenate([c[1] for c in coeffs])
    mcount = np.array([len(c[0]) for c in coeffs], np.int32)
    moff = np.concatenate([[0], np.cumsum(mcount)[:-1]]).astype(np.int32)
    W = np.ascontiguousarray(weights(np.asarray(seg), len(notes), int(FADE * sr)))
    nz = np.zeros(N)
    breath = np.broadcast_to(np.asarray(breath, float), (N,))  # per sample: a key's own amount, crossfaded
    if breath.any():
        rng = np.random.default_rng(seed)
        # the turbulence falls 6 dB per octave over NOISE_LP: radiated (rising 6 dB per octave) it lies as flat as the
        # recordings' floor between the harmonics, to 16 kHz
        nz = sosfilt(butter(2, [300, 18000], "bandpass", fs=sr, output="sos"), rng.standard_normal(N))
        nz = sosfilt(butter(1, NOISE_LP, "lowpass", fs=sr, output="sos"), nz)
        if NOISE_EQ:
            F = np.fft.rfftfreq(N, 1 / sr)
            fq, g = np.log(np.array([e[0] for e in NOISE_EQ])), np.array([e[1] for e in NOISE_EQ])
            gain = 10 ** (np.interp(np.log(np.maximum(F, 1.0)), fq, g) / 20)
            nz = np.fft.irfft(np.fft.rfft(nz) * gain, N)
        nz *= breath / np.std(nz)
        if burst is not None:
            nz *= burst
    f64 = lambda a: np.ascontiguousarray(a, float)
    one = lambda v: np.ascontiguousarray([v], float)
    u, p = np.zeros(N), np.zeros(N)
    lib().simulate_x(N, float(sr), f64(pm), f64(np.full(N, fr)), f64(np.full(N, mu)), len(notes), W,
                     f64(kick if kick is not None else np.zeros(N)), f64(tongue if tongue is not None else np.zeros(N)),
                     f64(nz), moff, mcount,
                     f64(E.real), f64(E.imag), f64(rT.real), f64(rT.imag),
                     *reed_modes(q), f64(np.broadcast_to(width, (N,))), float(y0), float(SOFT), float(sim.RHO),
                     f64([n.f for n in notes]), int(CARRY), u, p)
    return u, p


def radiate(u, notes, seg, sr):
    """The pressure at 1 m: each fingering's flow (under its crossfade weight) through its own flow-to-sound transfer
    (Z H). sim.radiate makes one mouthpiece pressure through the fingerings' impedances, then weights it out through
    each one's radiation: the old fingering's ringing (B-flat 3's 5th harmonic) left through the new one's holes, where
    it radiates 20 dB more easily, an 11 dB peak at the slur."""
    N = len(u)
    nfft = 1 << int(np.ceil(np.log2(N + sr)))
    freqs = np.fft.rfftfreq(nfft, 1 / sr)
    W = weights(seg, len(notes), int(FADE * sr))
    out = np.zeros(nfft)
    for i, note in enumerate(notes):
        if not W[:, i].any():
            continue
        Z, H = note.transfer(freqs)
        if RAD_EQ.get(note.midi):
            fq, g = np.log([e[0] for e in RAD_EQ[note.midi]]), np.array([e[1] for e in RAD_EQ[note.midi]])
            H = H * 10 ** (np.interp(np.log(np.maximum(freqs, 1.0)), fq, g) / 20)
        out += np.fft.irfft(np.fft.rfft(u * W[:, i], nfft) * Z * H, nfft)
    return out[:N]


def play(notes, seg, pm, fr, mu, width, y0, q, kick=None, tongue=None, breath=0.0, burst=None, os_=4, seed=1):
    """Inputs at 44.1 kHz; the pressure at 1 m at 44.1 kHz."""
    up = lambda a: np.repeat(a, os_)
    k2 = None
    if kick is not None:  # a seed is a waveform: spread over the upsampled samples, not repeated os_ times over
        k2 = up(kick) / os_
    width = up(np.broadcast_to(np.asarray(width, float), (len(pm),)))  # the reed's width per sample: the embouchure
    tg = None if tongue is None else np.interp(np.arange(len(pm) * os_) / os_, np.arange(len(pm)), tongue)
    breath = up(np.broadcast_to(np.asarray(breath, float), (len(pm),)))
    u, _ = simulate(notes, up(np.asarray(seg, np.int32)), up(pm), fr, mu, width, y0, q, kick=k2, tongue=tg, breath=breath,
                    burst=None if burst is None else up(burst), seed=seed, sr=SR * os_)
    x = radiate(u, notes, up(np.asarray(seg, np.int32)), SR * os_)
    return resample_poly(x, 1, os_)
