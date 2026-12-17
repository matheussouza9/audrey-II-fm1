// Renders the test presets through the ORIGINAL Daisy engine (Source/ +
// DaisySP) on the host, as Daisy hardware would: block size 4, parameters
// registered exactly like FeedbackSynthControls::registerParams.
// Only difference: sample rate 44.1 kHz and echo time max = the FM-1 cap,
// so both renders use the same knob-to-seconds mapping.
// Usage: ref_render <out_dir> [preset_name]
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>
#include "FeedbackSynthEngine.h"
#include "ParameterRegistry.h"
#include "DSPUtils.h"
extern "C" {
#include "audrey_config.h"
#include "presets.h"
#include "wav.h"
}

using namespace infrasonic;
using namespace std::placeholders;

#ifndef REF_BLOCK
#define REF_BLOCK 4
#endif
static constexpr int kBlock = REF_BLOCK;
static constexpr float kSr = 44100.0f;

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    const char *only = argc > 2 ? argv[2] : nullptr;
    for (int pi = 0; pi < PRESET_COUNT; ++pi) {
        const preset *p = &presets[pi];
        if (only && std::strcmp(only, p->name)) continue;
        auto *engine = new FeedbackSynth::Engine();
        engine->Init(kSr);
        ParameterRegistry<int> params;
        params.Init(kSr / kBlock);
        auto &E = *engine;
        params.Register(P_FREQ, 40.0f, 16.0f, 72.0f, std::bind(&FeedbackSynth::Engine::SetStringPitch, &E, _1), 0.2f);
        params.Register(P_GAIN, -60.0f, -60.0f, 12.0f, std::bind(&FeedbackSynth::Engine::SetFeedbackGain, &E, _1));
        params.Register(P_BODY, 0.001f, 0.001f, 0.1f, std::bind(&FeedbackSynth::Engine::SetFeedbackDelay, &E, _1), 1.0f, daisysp::Mapping::EXP);
        params.Register(P_LPF, 18000.0f, 100.0f, 18000.0f, std::bind(&FeedbackSynth::Engine::SetFeedbackLPFCutoff, &E, _1), 0.05f, daisysp::Mapping::LOG);
        params.Register(P_HPF, 250.0f, 10.0f, 4000.0f, std::bind(&FeedbackSynth::Engine::SetFeedbackHPFCutoff, &E, _1), 0.05f, daisysp::Mapping::LOG);
        params.Register(P_RMIX, 0.0f, 0.0f, 1.0f, std::bind(&FeedbackSynth::Engine::SetReverbMix, &E, _1));
        params.Register(P_RDECAY, 0.2f, 0.2f, 1.0f, std::bind(&FeedbackSynth::Engine::SetReverbFeedback, &E, _1));
        params.Register(P_ESEND, 0.0f, 0.0f, 1.0f, std::bind(&FeedbackSynth::Engine::SetEchoDelaySendAmount, &E, _1), 0.05f, daisysp::Mapping::EXP);
        params.Register(P_ETIME, 0.5f, 0.05f, AUDREY_ECHO_MAX_S, std::bind(&FeedbackSynth::Engine::SetEchoDelayTime, &E, _1), 0.1f, daisysp::Mapping::EXP);
        params.Register(P_EFB, 0.0f, 0.0f, 1.5f, std::bind(&FeedbackSynth::Engine::SetEchoDelayFeedback, &E, _1));
        params.Register(P_OUT, 0.5f, 0.0f, 1.0f, std::bind(&FeedbackSynth::Engine::SetOutputLevel, &E, _1), 0.05f, daisysp::Mapping::EXP);

        daisysp::Limiter limiter[2];
        limiter[0].Init();
        limiter[1].Init();

        const size_t frames = static_cast<size_t>(p->seconds * kSr) / kBlock * kBlock;
        std::vector<float> lr(frames * 2);
        float l[kBlock], r[kBlock];
        for (size_t off = 0; off < frames; off += kBlock) {
            const float t = static_cast<float>(off) / kSr;
            for (int k = 0; k < P_COUNT; ++k) {
                float n = preset_value(p, k, t);
                if (k == P_RDECAY) n = ftension(n, -3.0f);
                if (k == P_ETIME) n *= p->half_time ? 0.5f : 1.0f;
                params.UpdateNormalized(k, n);
            }
            params.Process();
            for (int i = 0; i < kBlock; ++i) engine->Process(0.0f, l[i], r[i]);
            limiter[0].ProcessBlock(l, kBlock, 0.7f);
            limiter[1].ProcessBlock(r, kBlock, 0.7f);
            for (int i = 0; i < kBlock; ++i) {
                lr[2 * (off + i)] = l[i];
                lr[2 * (off + i) + 1] = r[i];
            }
        }
        char path[512];
        std::snprintf(path, sizeof path, "%s/%s.ref.wav", dir, p->name);
        if (wav_write(path, lr.data(), static_cast<uint32_t>(frames), 44100)) { std::perror(path); return 1; }
    }
    return 0;
}
