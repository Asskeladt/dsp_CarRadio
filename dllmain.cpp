// Low-pass (приглушение высоких)
            g_lpState[ch] += alpha_lp * (in - g_lpState[ch]);
            float lpOut = g_lpState[ch];

            // High-pass (срез глубоких басов)
            float hpOut = alpha_hp * (g_hpState[ch] + lpOut - g_hpPrevIn[ch]);
            g_hpPrevIn[ch] = lpOut;
            g_hpState[ch] = hpOut;

            // Лёгкая сатурация + подмешивание помех
            float wet = std::tanh(hpOut * 1.35f) * 0.9f + noiseVal;
            float out = in * (1.0f - mix) + wet * mix;

            if (out > 1.0f) out = 1.0f;
            if (out < -1.0f) out = -1.0f;
            samples[idx] = (short int)(out * 32767.0f);
        }
    }

    if (peakBass > g_currentBass) g_currentBass = peakBass;
    if (peakMid > g_currentMid)   g_currentMid = peakMid;

    return numsamples;
}

static winampDSPModule g_mod = {
    "Car Radio Effect",
    nullptr,
    nullptr,
    Config,
    Init,
    ModifySamples,
    Quit,
    nullptr
};

winampDSPModule* getModule(int which) {
    return (which == 0) ? &g_mod : nullptr;
}

static winampDSPHeader g_hdr = {
    0x20,
    "Car Radio DSP",
    getModule
};

extern "C" __declspec(dllexport) winampDSPHeader* winampDSPGetHeader2() {
    return &g_hdr;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        g_hInst = hModule;
        g_mod.hDllInstance = hModule;
    }
    return TRUE;
}
