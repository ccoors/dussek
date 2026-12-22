/* proto/brass/lips.c's loop with the fingerings crossfaded (throwaway spike). Every fingering's modes run all the
   time, driven by the same flow; the mouthpiece pressure is their pressures weighted per sample (w[k * nseg + s]).
   lips.c switched the mode set from one sample to the next, and the new set's state did not hold the old pressure:
   a slur clicked. A fingering change moves the impedance over the crossfade, as the holes open; the reed's width
   comes per sample (the embouchure, per register, crossfaded with the fingering); tongue[k] (0 to 1) the tongue on
   the reed: at 1 it holds the reed shut, the breath behind it. */
#include <math.h>
#include <complex.h>
#include <stdlib.h>

void simulate_x(int N, double sr, const double *pm, const double *lipf, const double *mus, int nseg, const double *w,
                const double *kick, const double *tongue, const double *noise, const int *moff, const int *mcount,
                const double *Er, const double *Ei, const double *rr, const double *ri,
                int nlip, const double *lratio, const double *lq, const double *lsign,
                const double *lcomp, const double *width, double y0, double soft, double rho,
                const double *segf, int carry, double *u, double *p)
{
    double T = 1.0 / sr;
    int total = 0;
    for (int s = 0; s < nseg; s++) total += mcount[s];
    double complex *x = calloc(total, sizeof(double complex)), *xh = calloc(total, sizeof(double complex));
    double complex *E = malloc(total * sizeof(double complex)), *r = malloc(total * sizeof(double complex));
    for (int j = 0; j < total; j++) { E[j] = Er[j] + I * Ei[j]; r[j] = rr[j] + I * ri[j]; }
    double *Gs = calloc(nseg, sizeof(double));
    for (int s = 0; s < nseg; s++)
        for (int j = moff[s]; j < moff[s] + mcount[s]; j++) Gs[s] += 2.0 * rr[j];
    double *fm = malloc(total * sizeof(double));  /* each mode's frequency re its fingering's note (log) */
    int *segof = malloc(total * sizeof(int)), *partner = malloc(total * sizeof(int)), *taken = malloc(total * sizeof(int));
    double complex *rc = calloc(total, sizeof(double complex));  /* a gliding pair's residue this sample */
    for (int s = 0; s < nseg; s++)
        for (int j = moff[s]; j < moff[s] + mcount[s]; j++) {
            fm[j] = log(carg(E[j]) / (2.0 * M_PI * T) / segf[s]);
            segof[j] = s; partner[j] = -1; taken[j] = -1;
        }
    double ly[8] = {0}, lv[8] = {0};
    double uprev = 0.0, pprev = 0.0;
    for (int k = 0; k < N; k++) {
        const double *wk = w + (long)k * nseg;
        if (carry && k > 0) {  /* a fingering fading in takes the air column's vibration from the one sounding: each of
                                  its modes on the note's harmonics pairs with the old one at its harmonic number, and
                                  the pair runs as one mode whose frequency, damping and residue glide from the old to
                                  the new over the crossfade (the holes opening move the resonance). From rest, a slur
                                  was a new start without the tongue (8-17 dB dips, 100-200 ms to settle); two sets
                                  side by side drifted 0.4 cycles apart over the fade and the reed clicked as the old
                                  one left. Above the lattice's cutoff the modes lie between the harmonics: unpaired. */
            const double *wp = wk - nseg;
            for (int s = 0; s < nseg; s++) {
                if (wk[s] == 0.0 || wp[s] != 0.0) continue;
                int d = -1;
                for (int o = 0; o < nseg; o++) if (o != s && (d < 0 || wp[o] > wp[d])) d = o;
                if (d < 0 || wp[d] == 0.0) continue;
                for (int j = moff[s]; j < moff[s] + mcount[s]; j++) {
                    if (fm[j] > log(6.0)) continue;
                    int best = -1; double bd = 0.12;
                    for (int i = moff[d]; i < moff[d] + mcount[d]; i++)
                        if (taken[i] < 0 && fm[i] < log(6.0) && fabs(fm[i] - fm[j]) < bd) { bd = fabs(fm[i] - fm[j]); best = i; }
                    if (best >= 0) { partner[j] = best; taken[best] = j; x[j] = x[best]; }
                }
            }
        }
        double G = 0.0;
        for (int s = 0; s < nseg; s++) G += wk[s] * Gs[s];
        double dp = pm[k] - pprev, y = y0;
        for (int l = 0; l < nlip; l++) {
            double wl = 2.0 * M_PI * lipf[k] * lratio[l];
            lv[l] += T * (lsign[l] * lcomp[l] * dp / mus[k] - wl / lq[l] * lv[l] - wl * wl * ly[l]);
            if (l == 0 && kick[k] != 0.0) lv[l] += kick[k];
            ly[l] += T * lv[l];
            if (tongue[k] >= 1.0) { ly[l] = l == 0 ? -y0 : 0.0; lv[l] = 0.0; }  /* the tongue holds the reed shut */
            y += ly[l];
        }
        double S = soft > 0.0 ? width[k] * 0.5 * (y + sqrt(y * y + soft * soft)) : (y > 0.0 ? width[k] * y : 0.0);
        S *= 1.0 - tongue[k];  /* the tongue on the reed: the opening closes under it, opens as it lets go */
        double ph = 0.0;
        for (int s = 0; s < nseg; s++) {
            double ps = 0.0;
            if (wk[s] == 0.0) {  /* a fingering not sounding rests: its modes start from rest when it fades in (run
                                    all along, they rang with the last note's harmonics: B-flat 4's 3rd on D5's 4th
                                    peak, a squeak on the slur) */
                for (int j = moff[s]; j < moff[s] + mcount[s]; j++) xh[j] = 0.0;
                continue;
            }
            for (int j = moff[s]; j < moff[s] + mcount[s]; j++) {
                if (taken[j] >= 0) continue;  /* runs in its pair, under the new mode */
                if (partner[j] >= 0) {
                    int i = partner[j];
                    double wd = wk[segof[i]], a = wk[s] / (wk[s] + wd);
                    double complex Ek = cexp((1.0 - a) * clog(E[i]) + a * clog(E[j]));
                    rc[j] = (1.0 - a) * r[i] + a * r[j];
                    xh[j] = Ek * x[j] + rc[j] * uprev * Ek;
                    ph += (wk[s] + wd) * 2.0 * creal(xh[j]);
                    continue;
                }
                xh[j] = E[j] * x[j] + r[j] * uprev * E[j];
                ps += 2.0 * creal(xh[j]);
            }
            ph += wk[s] * ps;
        }
        double P = pm[k] - ph, uk = 0.0;
        if (S > 0.0) {
            double b = 2.0 * S * S * G / rho, c = 2.0 * S * S * fabs(P) / rho;
            uk = copysign(-b / 2.0 + sqrt(b * b / 4.0 + c), P);
        }
        uk += noise[k] * fabs(uk);
        for (int s = 0; s < nseg; s++)
            for (int j = moff[s]; j < moff[s] + mcount[s]; j++) {
                if (taken[j] >= 0) {
                    if (wk[s] == 0.0) { partner[taken[j]] = -1; taken[j] = -1; }  /* the old one gone: the new runs alone */
                    x[j] = 0.0;
                    continue;
                }
                if (partner[j] >= 0) {
                    if (wk[s] == 0.0) {  /* the new one faded out again: the old one goes on from the pair */
                        x[partner[j]] = xh[j] + rc[j] * uk; taken[partner[j]] = -1; partner[j] = -1; x[j] = 0.0;
                    } else x[j] = xh[j] + rc[j] * uk;
                    continue;
                }
                x[j] = wk[s] == 0.0 ? 0.0 : xh[j] + r[j] * uk;
            }
        double pk = ph + G * uk;
        u[k] = uk; p[k] = pk; uprev = uk; pprev = pk;
    }
    free(x); free(xh); free(E); free(r); free(Gs); free(fm); free(segof); free(partner); free(taken); free(rc);
}
