#include <math.h>

// Scalar translation of the supplied AXFX HandleReverb. Delay offsets are bytes.
static float advance_line(struct AXFX_REVSTD_DELAYLINE* line, float sample)
{
    line->inputs[line->inPoint / 4] = sample;
    line->lastOutput = line->inputs[line->outPoint / 4];
    if ((line->inPoint += 4) == line->length) line->inPoint = 0;
    if ((line->outPoint += 4) == line->length) line->outPoint = 0;
    return line->lastOutput;
}

static float all_pass(struct AXFX_REVSTD_DELAYLINE* line, float coeff, float input)
{
    float prev = line->lastOutput;
    float next = fmaf(coeff, prev, input);
    advance_line(line, next);
    return fmaf(-coeff, next, prev);
}

static void HandleReverb(long* samples, struct AXFX_REVSTD_WORK* rv)
{
    float wet = rv->level * 0.6f;
    for (int ch = 0; ch < 3; ++ch) {
        int k = 2 * ch;
        for (int i = 0; i < 160; ++i, ++samples) {
            float dry = *samples, input = dry;
            if (rv->preDelayTime) {
                if (rv->preDelayTime < 2) OSPanic(__FILE__, __LINE__, "AXFX predelay");
                input = *rv->preDelayPtr[ch];
                *rv->preDelayPtr[ch]++ = dry;
                if (rv->preDelayPtr[ch] == rv->preDelayLine[ch] + rv->preDelayTime - 1)
                    rv->preDelayPtr[ch] = rv->preDelayLine[ch];
            }
            float sum = 0;
            for (int j = k; j < k + 2; ++j) {
                struct AXFX_REVSTD_DELAYLINE* line = &rv->C[j];
                sum += advance_line(line, fmaf(rv->combCoef[j], line->lastOutput, input));
            }
            float first = all_pass(&rv->AP[k], rv->allPassCoeff, sum);
            rv->lpLastout[ch] = fmaf(rv->damping, rv->lpLastout[ch], first * 0.3f);
            float second = all_pass(&rv->AP[k + 1], rv->allPassCoeff, rv->lpLastout[ch]);
            *samples = (long) fmaf(wet, second, (0.6f - wet) * dry);
        }
    }
}
