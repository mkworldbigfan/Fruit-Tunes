#include "app_state.h"

static float beatLpBass2 = 0.0f;
static float beatPrevHigh = 0.0f;
static float beatFluxPrev = 0.0f;
static float beatFluxPrev2 = 0.0f;
static float beatFluxPrevTime = -1.0f;
static float beatFluxVar = 0.01f;
static bool bpmInitialLocked = false;

void reset_beat_tracking(bool resetTag) {
    beatQueueHead = 0;
    beatQueueTail = 0;
    beatLpBass = 0.0f;
    beatLpBass2 = 0.0f;
    beatLpMid = 0.0f;
    beatPrevBass = 0.0f;
    beatPrevMid = 0.0f;
    beatPrevHigh = 0.0f;
    beatFluxPrev = 0.0f;
    beatFluxPrev2 = 0.0f;
    beatFluxPrevTime = -1.0f;
    beatAvgEnergy = 0.02f;
    beatFluxVar = 0.01f;
    lastDetectedBeatTime = -1.0f;
    nextVisualBeatTime = 0.0f;
    visualBeatLocked = false;
    visualPhaseLocked = false;
    visualOffbeatStreak = 0;
    beatSideToggle = false;
    osfWriteIdx = 0;
    osfCount = 0;
    osfFramesSinceCalc = 0;
    bpmLastCand = 120.0f;
    bpmCandVotes = 0;
    bpmInitialLocked = false;
    if (resetTag) hasTrackBpmTag = false;
}

static float sample_acf_interp(const float* acf, int maxLag, float lag) {
    int iLag = (int)lag;
    float frac = lag - (float)iLag;
    if (iLag < 1 || iLag + 1 > maxLag) return 0.0f;
    return acf[iLag] * (1.0f - frac) + acf[iLag + 1] * frac;
}

static float eval_bpm_comb(const float* acf, int maxLag, float envRate, float bpm) {
    float lag = envRate * 60.0f / bpm;
    if (lag < 4.0f || lag >= (float)maxLag) return -1.0f;

    float wSum = 1.0f;
    float score = sample_acf_interp(acf, maxLag, lag);

    if (lag * 2.0f <= (float)(maxLag - 1)) {
        score += 0.65f * sample_acf_interp(acf, maxLag, lag * 2.0f);
        wSum += 0.65f;
    }
    if (lag * 3.0f <= (float)(maxLag - 1)) {
        score += 0.40f * sample_acf_interp(acf, maxLag, lag * 3.0f);
        wSum += 0.40f;
    }
    if (lag * 4.0f <= (float)(maxLag - 1)) {
        score += 0.25f * sample_acf_interp(acf, maxLag, lag * 4.0f);
        wSum += 0.25f;
    }

    score /= wSum;
    if (score <= 0.0f) return score;

    float logDist = log2f(bpm / 120.0f) / 0.60f;
    float prior = expf(-0.5f * logDist * logDist);
    score *= (0.62f + 0.38f * prior);

    if (bpmInitialLocked && fabsf(bpm - detectedBPM) < 2.5f) {
        score *= 1.05f;
    }
    return score;
}

static void guess_bpm_magic(float envRate) {
    int n = (osfCount < OSF_LEN) ? osfCount : OSF_LEN;
    if (n < 180 || envRate <= 1.0f) return;

    static float env[OSF_LEN];
    static float acf[264];

    int start = (osfWriteIdx - n + OSF_LEN) % OSF_LEN;
    float mean = 0.0f;
    for (int i = 0; i < n; i++) {
        float v = osfBuf[(start + i) % OSF_LEN];
        env[i] = v;
        mean += v;
    }
    mean /= (float)n;

    float energySum = 0.0f;
    for (int i = 0; i < n; i++) {
        env[i] -= mean;
        energySum += env[i] * env[i];
    }
    float varPerSample = energySum / (float)n;
    if (varPerSample < 1e-6f) return;

    int maxLag = n / 2;
    if (maxLag > 260) maxLag = 260;
    if (maxLag < 40) return;

    acf[0] = 1.0f;
    for (int lag = 1; lag <= maxLag; lag++) {
        int count = n - lag;
        float s = 0.0f;
        for (int i = 0; i < count; i++) {
            s += env[i] * env[i + lag];
        }
        acf[lag] = s / ((float)count * varPerSample);
    }

    const int numSteps = 281;
    static float scores[281];
    int bestIdx = -1;
    float bestScore = -1.0f;

    for (int k = 0; k < numSteps; k++) {
        float bpm = 60.0f + (float)k * 0.5f;
        float sc = eval_bpm_comb(acf, maxLag, envRate, bpm);
        scores[k] = sc;
        if (sc > bestScore) {
            bestScore = sc;
            bestIdx = k;
        }
    }

    if (bestIdx < 0 || bestScore <= 0.08f) return;

    float refinedBpm = 60.0f + (float)bestIdx * 0.5f;
    if (bestIdx > 0 && bestIdx + 1 < numSteps) {
        float y0 = scores[bestIdx - 1];
        float y1 = scores[bestIdx];
        float y2 = scores[bestIdx + 1];
        float denom = (y0 - 2.0f * y1 + y2);
        if (fabsf(denom) > 1e-6f) {
            float delta = 0.5f * (y0 - y2) / denom;
            if (delta > -0.5f && delta < 0.5f) {
                refinedBpm += delta * 0.5f;
            }
        }
    }

    if (refinedBpm < 92.0f && refinedBpm * 2.0f <= 190.0f) {
        float dblScore = eval_bpm_comb(acf, maxLag, envRate, refinedBpm * 2.0f);
        if (dblScore >= bestScore * 0.92f) {
            refinedBpm *= 2.0f;
            bestScore = dblScore;
        }
    } else if (refinedBpm > 168.0f && refinedBpm * 0.5f >= 72.0f) {
        float halfScore = eval_bpm_comb(acf, maxLag, envRate, refinedBpm * 0.5f);
        if (halfScore >= bestScore * 0.92f) {
            refinedBpm *= 0.5f;
            bestScore = halfScore;
        }
    }

    if (fabsf(refinedBpm - bpmLastCand) < 3.0f) {
        bpmCandVotes++;
    } else {
        bpmLastCand = refinedBpm;
        bpmCandVotes = 1;
    }

    if (!bpmInitialLocked) {
        if (bestScore > 0.14f || bpmCandVotes >= 2) {
            detectedBPM = refinedBpm;
            bpmInitialLocked = true;
        }
    } else {
        float diff = fabsf(refinedBpm - detectedBPM);
        if (diff <= 4.0f) {
            detectedBPM = detectedBPM * 0.82f + refinedBpm * 0.18f;
        } else {
            bool isOctaveFlip = (fabsf(refinedBpm - detectedBPM * 2.0f) < 6.0f ||
                                 fabsf(refinedBpm * 2.0f - detectedBPM) < 6.0f);
            int neededVotes = isOctaveFlip ? 4 : 3;
            if (bpmCandVotes >= neededVotes) {
                detectedBPM = detectedBPM * 0.45f + refinedBpm * 0.55f;
                bpmCandVotes = 1;
            }
        }
    }
}

void do_the_bpm_thingy(const int16_t* pcm, int frames) {
    if (!pcm || frames <= 0 || currentSampleRate <= 0) return;

    const int subWin = 512;
    int offset = 0;
    float sr = (float)currentSampleRate;
    float aBass = 1.0f - expf(-2.0f * 3.14159265f * 150.0f / sr);
    float aMid  = 1.0f - expf(-2.0f * 3.14159265f * 1600.0f / sr);

    float minGap = ((hasTrackBpmTag || bpmInitialLocked) && detectedBPM > 40.0f)
                   ? (60.0f / detectedBPM) * 0.55f : 0.24f;
    if (minGap < 0.20f) minGap = 0.20f;
    if (minGap > 0.48f) minGap = 0.48f;

    while (offset < frames) {
        int count = frames - offset;
        if (count > subWin) count = subWin;

        float sumBass = 0.0f;
        float sumMid = 0.0f;
        float sumHigh = 0.0f;
        for (int i = 0; i < count; i++) {
            int idx = (offset + i) * 2;
            float mono = ((float)pcm[idx] + (float)pcm[idx + 1]) * (0.5f / 32768.0f);
            beatLpBass  += aBass * (mono - beatLpBass);
            beatLpBass2 += aBass * (beatLpBass - beatLpBass2);
            beatLpMid   += aMid  * (mono - beatLpMid);
            float b = beatLpBass2;
            float m = beatLpMid - beatLpBass2;
            float h = mono - beatLpMid;
            sumBass += b * b;
            sumMid  += m * m;
            sumHigh += h * h;
        }

        float invN = 1.0f / (float)count;
        float rmsBass = sqrtf(sumBass * invN);
        float rmsMid  = sqrtf(sumMid  * invN);
        float rmsHigh = sqrtf(sumHigh * invN);

        float logBass = log1pf(rmsBass * 45.0f);
        float logMid  = log1pf(rmsMid  * 45.0f);
        float logHigh = log1pf(rmsHigh * 45.0f);

        float fBass = logBass - beatPrevBass; if (fBass < 0.0f) fBass = 0.0f;
        float fMid  = logMid  - beatPrevMid;  if (fMid  < 0.0f) fMid  = 0.0f;
        float fHigh = logHigh - beatPrevHigh; if (fHigh < 0.0f) fHigh = 0.0f;
        beatPrevBass = logBass;
        beatPrevMid  = logMid;
        beatPrevHigh = logHigh;

        float flux = fBass * 1.50f + fMid * 0.75f + fHigh * 0.35f;
        osfBuf[osfWriteIdx] = flux;
        osfWriteIdx = (osfWriteIdx + 1) % OSF_LEN;
        if (osfCount < OSF_LEN) osfCount++;
        osfFramesSinceCalc++;

        float diff = flux - beatAvgEnergy;
        beatAvgEnergy += 0.035f * diff;
        beatFluxVar   += 0.035f * (diff * diff - beatFluxVar);
        float thresh = beatAvgEnergy + 1.15f * sqrtf(beatFluxVar + 1e-6f);
        if (thresh < beatAvgEnergy * 1.45f) thresh = beatAvgEnergy * 1.45f;
        if (thresh < 0.06f) thresh = 0.06f;

        float frameTime = (float)((double)(samplesFed + (uint64_t)offset) / (double)currentSampleRate);
        float totalRms = rmsBass + rmsMid + rmsHigh;

        if (beatFluxPrev >= beatFluxPrev2 && beatFluxPrev >= flux &&
            beatFluxPrev > thresh && totalRms > 0.004f && beatFluxPrevTime >= 0.0f &&
            (lastDetectedBeatTime < 0.0f || (beatFluxPrevTime - lastDetectedBeatTime) >= minGap)) {
            lastDetectedBeatTime = beatFluxPrevTime;
            int nextTail = (beatQueueTail + 1) % MAX_PENDING_BEATS;
            if (nextTail != beatQueueHead) {
                pendingBeatTimes[beatQueueTail] = beatFluxPrevTime;
                beatQueueTail = nextTail;
            }
        }

        beatFluxPrev2 = beatFluxPrev;
        beatFluxPrev = flux;
        beatFluxPrevTime = frameTime;
        offset += count;
    }

    if (!hasTrackBpmTag && osfFramesSinceCalc >= 56 && osfCount >= 180) {
        osfFramesSinceCalc = 0;
        guess_bpm_magic((float)currentSampleRate / (float)subWin);
    }

    samplesFed += (uint64_t)frames;
}

