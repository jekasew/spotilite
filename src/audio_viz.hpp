#pragma once

#ifndef WIN32_LEAN_MEAN
#define WIN32_LEAN_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <ksmedia.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <system_error>
#include <thread>

namespace sl {

inline constexpr size_t kVizFftSize = 1024;
inline constexpr size_t kVizBands = 24;

inline constexpr GUID kClsidMMDeviceEnumerator = {0xbcde0395, 0xe52f, 0x467c, {0x8e,0x3d, 0xc4,0x57,0x92,0x91,0x69,0x2e}};
inline constexpr GUID kIidUnknown              = {0x00000000, 0x0000, 0x0000, {0xc0,0x00, 0x00,0x00,0x00,0x00,0x00,0x46}};
inline constexpr GUID kIidIMMDeviceEnumerator  = {0xa95664d2, 0x9614, 0x4f35, {0xa7,0x46, 0xde,0x8d,0xb6,0x36,0x17,0xe6}};
inline constexpr GUID kIidIAudioClient         = {0x1cb9ad4c, 0xdbfa, 0x4c32, {0xb1,0x78, 0xc2,0xf5,0x68,0xa7,0x03,0xb2}};
inline constexpr GUID kIidIAudioCaptureClient  = {0xc8adbd64, 0xe71e, 0x48a0, {0xa4,0xde, 0x18,0x5c,0x39,0x5c,0xd3,0x17}};
inline constexpr GUID kIidHandler              = {0x41d949ab, 0x9862, 0x444a, {0x80,0xf6, 0xc2,0x61,0x33,0x4d,0xa5,0xeb}};
inline constexpr GUID kIidAgile                = {0x94ea2b94, 0xe9cc, 0x49e0, {0xc0,0xff, 0xee,0x64,0xca,0x8f,0x5b,0x90}};
inline constexpr GUID kSubformatIeeeFloat      = {0x00000003, 0x0000, 0x0010, {0x80,0x00, 0x00,0xaa,0x00,0x38,0x9b,0x71}};

inline void compute_fft_radix2(std::array<float, kVizFftSize>& re, std::array<float, kVizFftSize>& im) {
    constexpr size_t N = kVizFftSize;
    size_t j = 0;
    for (size_t i = 1; i < N; ++i) {
        size_t bit = N >> 1;
        while (j & bit) {
            j ^= bit;
            bit >>= 1;
        }
        j ^= bit;
        if (i < j) {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }
    constexpr float kTwoPi = 6.2831853071795864769f;
    for (size_t len = 2; len <= N; len <<= 1) {
        float ang = -kTwoPi / static_cast<float>(len);
        float wlen_re = std::cos(ang);
        float wlen_im = std::sin(ang);
        for (size_t i = 0; i < N; i += len) {
            float w_re = 1.0f;
            float w_im = 0.0f;
            size_t half = len >> 1;
            for (size_t k = 0; k < half; ++k) {
                float u_re = re[i + k];
                float u_im = im[i + k];
                float v_re = re[i + k + half] * w_re - im[i + k + half] * w_im;
                float v_im = re[i + k + half] * w_im + im[i + k + half] * w_re;
                re[i + k] = u_re + v_re;
                im[i + k] = u_im + v_im;
                re[i + k + half] = u_re - v_re;
                im[i + k + half] = u_im - v_im;
                float next_re = w_re * wlen_re - w_im * wlen_im;
                w_im = w_re * wlen_im + w_im * wlen_re;
                w_re = next_re;
            }
        }
    }
}

inline void compute_musical_bands(const std::array<float, kVizFftSize>& ring_mono,
                                  size_t write_pos,
                                  uint32_t sample_rate,
                                  float& macro_peak,
                                  std::array<float, kVizBands>& out_bands) {
    if (sample_rate < 8000) sample_rate = 48000;
    std::array<float, kVizFftSize> re{};
    std::array<float, kVizFftSize> im{};
    static const auto window = [] {
        std::array<float, kVizFftSize> result{};
        constexpr float kTwoPi = 6.2831853071795864769f;
        for (size_t i = 0; i < result.size(); ++i)
            result[i] = 0.5f * (1.0f - std::cos(kTwoPi * float(i) / float(kVizFftSize - 1)));
        return result;
    }();
    double sum_sq = 0.0;
    for (size_t i = 0; i < kVizFftSize; ++i) {
        float s = ring_mono[(write_pos + i) % kVizFftSize];
        sum_sq += static_cast<double>(s) * static_cast<double>(s);
        re[i] = s * window[i];
    }

    float rms = static_cast<float>(std::sqrt(sum_sq / static_cast<double>(kVizFftSize)));
    if (rms < 0.0015f) {
        out_bands.fill(0.0f);
        macro_peak = std::max(0.32f, macro_peak * 0.996f);
        return;
    }

    compute_fft_radix2(re, im);

    float min_freq = 50.0f;
    float max_freq = std::min(10000.0f, static_cast<float>(sample_rate) * 0.45f);
    float bin_hz = static_cast<float>(sample_rate) / static_cast<float>(kVizFftSize);
    float frame_max = 0.0f;
    std::array<float, kVizBands> raw_log{};

    for (size_t b = 0; b < kVizBands; ++b) {
        float t0 = static_cast<float>(b) / static_cast<float>(kVizBands);
        float t1 = static_cast<float>(b + 1) / static_cast<float>(kVizBands);
        float f0 = min_freq * std::pow(max_freq / min_freq, t0);
        float f1 = min_freq * std::pow(max_freq / min_freq, t1);
        size_t k0 = std::clamp(static_cast<size_t>(std::floor(f0 / bin_hz)), size_t{1}, kVizFftSize / 2 - 1);
        size_t k1 = std::clamp(static_cast<size_t>(std::ceil(f1 / bin_hz)), k0, kVizFftSize / 2 - 1);

        double band_sq = 0.0;
        for (size_t k = k0; k <= k1; ++k) {
            float m = std::sqrt(re[k] * re[k] + im[k] * im[k]) / static_cast<float>(kVizFftSize * 0.25f);
            band_sq += static_cast<double>(m) * static_cast<double>(m);
        }
        float band_rms = static_cast<float>(std::sqrt(band_sq / static_cast<double>(k1 - k0 + 1)));
        float tilt = 1.0f + 0.65f * t0;
        float val = std::log1p(band_rms * 22.0f * tilt);
        raw_log[b] = val;
        if (val > frame_max) frame_max = val;
    }

    // Slow macro follower preserves quiet vs loud song dynamics instead of flattening everything to 100%.
    macro_peak = std::max(0.32f, std::max(frame_max, macro_peak * 0.9985f));
    for (size_t b = 0; b < kVizBands; ++b) {
        float norm = std::clamp(raw_log[b] / macro_peak, 0.0f, 1.0f);
        out_bands[b] = std::pow(norm, 1.15f);
    }
}

class AudioVisualizer {
public:
    AudioVisualizer() = default;
    ~AudioVisualizer() { set_enabled(false); }

    AudioVisualizer(const AudioVisualizer&) = delete;
    AudioVisualizer& operator=(const AudioVisualizer&) = delete;

    bool set_enabled(bool on) {
        if (on == running_.load()) return true;
        if (on) {
            stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!stop_) return false;
            running_.store(true);
            try {
                worker_ = std::thread([this] { capture_loop(); });
            } catch (const std::system_error&) {
                running_.store(false);
                CloseHandle(stop_);
                stop_ = nullptr;
                return false;
            }
        } else {
            running_.store(false);
            SetEvent(stop_);
            if (worker_.joinable()) worker_.join();
            CloseHandle(stop_);
            stop_ = nullptr;
            std::lock_guard lock(mtx_);
            bands_.fill(0.0f);
            has_signal_ = false;
        }
        return true;
    }

    bool is_enabled() const { return running_.load(); }
    bool read_bands(std::array<float, kVizBands>& out) const {
        std::lock_guard<std::mutex> lk(mtx_);
        out = bands_;
        return has_signal_;
    }

private:
    enum class ActivationTypeX : int32_t { Default = 0, ProcessLoopback = 1 };
    enum class ProcessLoopbackModeX : int32_t { IncludeTree = 0, ExcludeTree = 1 };
    struct ProcessLoopbackParamsX {
        DWORD TargetProcessId;
        ProcessLoopbackModeX ProcessLoopbackMode;
    };
    struct ActivationParamsX {
        ActivationTypeX ActivationType;
        union {
            ProcessLoopbackParamsX ProcessLoopbackParams;
        };
    };

    class CompletionHandler final : public IActivateAudioInterfaceCompletionHandler {
    public:
        LONG ref = 1;
        HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        HRESULT res = E_FAIL;
        IAudioClient* client = nullptr;
        ~CompletionHandler() { if (client) client->Release(); if (ev) CloseHandle(ev); }

        ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&ref)); }
        ULONG STDMETHODCALLTYPE Release() override {
            ULONG r = static_cast<ULONG>(InterlockedDecrement(&ref));
            if (r == 0) delete this;
            return r;
        }
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
            if (!ppv) return E_POINTER;
            if (IsEqualIID(riid, kIidUnknown) || IsEqualIID(riid, kIidHandler) || IsEqualIID(riid, kIidAgile)) {
                *ppv = this;
                AddRef();
                return S_OK;
            }
            *ppv = nullptr;
            return E_NOINTERFACE;
        }
        HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) override {
            IUnknown* unk = nullptr;
            HRESULT hr = op->GetActivateResult(&res, &unk);
            if (SUCCEEDED(hr) && SUCCEEDED(res) && unk) {
                unk->QueryInterface(kIidIAudioClient, reinterpret_cast<void**>(&client));
                unk->Release();
            }
            if (ev) SetEvent(ev);
            return S_OK;
        }
    };

    std::atomic<bool> running_{false};
    HANDLE stop_ = nullptr;
    std::thread worker_;

    mutable std::mutex mtx_;
    std::array<float, kVizBands> bands_{};
    bool has_signal_ = false;

    static float sample_to_float(const BYTE* p, WORD bits, bool is_float) {
        if (is_float && bits == 32) {
            float v = 0.0f;
            std::memcpy(&v, p, sizeof(float));
            return std::isfinite(v) ? std::clamp(v, -1.0f, 1.0f) : 0.0f;
        }
        if (!is_float && bits == 16) {
            int16_t v = 0;
            std::memcpy(&v, p, sizeof(int16_t));
            return static_cast<float>(v) / 32768.0f;
        }
        if (!is_float && bits == 32) {
            int32_t v = 0;
            std::memcpy(&v, p, sizeof(int32_t));
            return static_cast<float>(static_cast<double>(v) / 2147483648.0);
        }
        return 0.0f;
    }

    static bool is_ieee_float_format(const WAVEFORMATEX* wf) {
        if (!wf) return false;
        if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
        if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
            const auto* wfe = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
            return IsEqualGUID(wfe->SubFormat, kSubformatIeeeFloat) != 0;
        }
        return false;
    }

    void decay_frame(float& macro_peak) {
        macro_peak = std::max(0.32f, macro_peak * 0.996f);
        std::lock_guard<std::mutex> lk(mtx_);
        bool any = false;
        for (size_t i = 0; i < kVizBands; ++i) {
            bands_[i] *= 0.78f;
            if (bands_[i] < 0.01f) bands_[i] = 0.0f;
            else any = true;
        }
        has_signal_ = any;
    }

    void apply_raw_bands(const std::array<float, kVizBands>& raw) {
        std::lock_guard<std::mutex> lk(mtx_);
        bool any = false;
        for (size_t i = 0; i < kVizBands; ++i) {
            float cur = bands_[i];
            float target = raw[i];
            float alpha = (target > cur) ? 0.62f : 0.22f;
            cur += (target - cur) * alpha;
            if (cur < 0.01f) cur = 0.0f;
            else any = true;
            bands_[i] = cur;
        }
        has_signal_ = any;
    }

    bool open_process_loopback(HMODULE mmdev_mod,
                                      IAudioClient** out_client,
                                      WORD& bits_out,
                                      WORD& ch_out,
                                      WORD& align_out,
                                      uint32_t& sr_out,
                                      bool& is_float_out) {
        if (!mmdev_mod) return false;
        using ActFn = HRESULT (WINAPI*)(LPCWSTR, REFIID, PROPVARIANT*,
                                        IActivateAudioInterfaceCompletionHandler*,
                                        IActivateAudioInterfaceAsyncOperation**);
        auto fnAct = reinterpret_cast<ActFn>(reinterpret_cast<void*>(
            GetProcAddress(mmdev_mod, "ActivateAudioInterfaceAsync")));
        if (!fnAct) return false;

        ActivationParamsX ap{};
        ap.ActivationType = ActivationTypeX::ProcessLoopback;
        ap.ProcessLoopbackParams.TargetProcessId = GetCurrentProcessId();
        ap.ProcessLoopbackParams.ProcessLoopbackMode = ProcessLoopbackModeX::IncludeTree;
        PROPVARIANT pv{};
        pv.vt = VT_BLOB;
        pv.blob.cbSize = sizeof(ap);
        pv.blob.pBlobData = reinterpret_cast<BYTE*>(&ap);

        auto* handler = new CompletionHandler();
        IActivateAudioInterfaceAsyncOperation* op = nullptr;
        HRESULT hr = fnAct(L"VAD\\Process_Loopback", kIidIAudioClient, &pv, handler, &op);
        bool ok = false;
        if (SUCCEEDED(hr) && handler->ev) {
            HANDLE events[] = {stop_, handler->ev};
            if (WaitForMultipleObjects(2, events, FALSE, 2500) == WAIT_OBJECT_0 + 1 &&
                SUCCEEDED(handler->res) && handler->client) {
                WAVEFORMATEX fmt{};
                fmt.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
                fmt.nChannels = 2;
                fmt.nSamplesPerSec = 48000;
                fmt.wBitsPerSample = 32;
                fmt.nBlockAlign = 8;
                fmt.nAvgBytesPerSec = 48000 * 8;
                HRESULT init_hr = handler->client->Initialize(
                    AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 1000000, 0, &fmt, nullptr);
                if (SUCCEEDED(init_hr)) {
                    *out_client = handler->client;
                    handler->client = nullptr;
                    bits_out = 32;
                    ch_out = 2;
                    align_out = 8;
                    sr_out = 48000;
                    is_float_out = true;
                    ok = true;
                }
            }
        }
        if (op) op->Release();
        handler->Release();
        return ok;
    }

    void capture_loop() {
        HRESULT hr_com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool com_init = SUCCEEDED(hr_com);
        HMODULE mmdev_mod = LoadLibraryW(L"mmdevapi.dll");

        std::array<float, kVizFftSize> ring{};
        size_t write_pos = 0;
        float macro_peak = 0.35f;

        while (running_.load()) {
            IMMDeviceEnumerator* enumerator = nullptr;
            IMMDevice* device = nullptr;
            IAudioClient* client = nullptr;
            IAudioCaptureClient* capture = nullptr;
            WAVEFORMATEX* wf = nullptr;

            auto cleanup = [&]() {
                if (client) client->Stop();
                if (capture) capture->Release();
                if (wf) CoTaskMemFree(wf);
                if (client) client->Release();
                if (device) device->Release();
                if (enumerator) enumerator->Release();
            };

            bool is_float = true;
            WORD bits = 32;
            WORD ch = 2;
            WORD align = 8;
            uint32_t sample_rate = 48000;

            bool process_scoped = open_process_loopback(mmdev_mod, &client, bits, ch, align, sample_rate, is_float);
            if (!running_.load()) { cleanup(); break; }
            if (!process_scoped) {
                HRESULT hr = CoCreateInstance(kClsidMMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                              kIidIMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator));
                if (FAILED(hr) || !enumerator) {
                    cleanup();
                    decay_frame(macro_peak);
                    WaitForSingleObject(stop_, 400);
                    continue;
                }
                hr = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device);
                if (FAILED(hr) || !device) {
                    cleanup();
                    decay_frame(macro_peak);
                    WaitForSingleObject(stop_, 400);
                    continue;
                }
                hr = device->Activate(kIidIAudioClient, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
                if (FAILED(hr) || !client) {
                    cleanup();
                    decay_frame(macro_peak);
                    WaitForSingleObject(stop_, 400);
                    continue;
                }
                hr = client->GetMixFormat(&wf);
                if (FAILED(hr) || !wf || wf->nChannels == 0 || wf->nBlockAlign == 0) {
                    cleanup();
                    decay_frame(macro_peak);
                    WaitForSingleObject(stop_, 400);
                    continue;
                }
                is_float = is_ieee_float_format(wf);
                bits = wf->wBitsPerSample;
                ch = wf->nChannels;
                align = wf->nBlockAlign;
                sample_rate = wf->nSamplesPerSec;

                hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK,
                                        1000000, 0, wf, nullptr);
                if (FAILED(hr)) {
                    cleanup();
                    decay_frame(macro_peak);
                    WaitForSingleObject(stop_, 400);
                    continue;
                }
            }

            HRESULT hr = client->GetService(kIidIAudioCaptureClient, reinterpret_cast<void**>(&capture));
            if (FAILED(hr) || !capture) {
                cleanup();
                decay_frame(macro_peak);
                WaitForSingleObject(stop_, 400);
                continue;
            }

            hr = client->Start();
            if (FAILED(hr)) {
                cleanup();
                decay_frame(macro_peak);
                WaitForSingleObject(stop_, 400);
                continue;
            }

            uint64_t last_packet_tick = GetTickCount64();

            while (running_.load()) {
                UINT32 pkt_frames = 0;
                hr = capture->GetNextPacketSize(&pkt_frames);
                if (FAILED(hr)) break;

                bool got_audio = false;
                while (pkt_frames > 0 && running_.load()) {
                    BYTE* data = nullptr;
                    UINT32 frames = 0;
                    DWORD flags = 0;
                    hr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                    if (FAILED(hr)) break;

                    if (frames > 0) {
                        bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || !data;
                        if (!silent) got_audio = true;
                        size_t step = (align >= ch) ? (align / ch) : 0;
                        for (UINT32 f = 0; f < frames; ++f) {
                            float mono = 0.0f;
                            if (!silent && step > 0) {
                                const BYTE* frame_ptr = data + static_cast<size_t>(f) * align;
                                for (WORD c = 0; c < ch; ++c) {
                                    mono += sample_to_float(frame_ptr + static_cast<size_t>(c) * step, bits, is_float);
                                }
                                mono /= static_cast<float>(ch);
                            }
                            ring[write_pos] = mono;
                            write_pos = (write_pos + 1) % kVizFftSize;
                        }
                    }
                    capture->ReleaseBuffer(frames);
                    if (FAILED(capture->GetNextPacketSize(&pkt_frames))) {
                        pkt_frames = 0;
                        hr = E_FAIL;
                        break;
                    }
                }
                if (FAILED(hr)) break;

                uint64_t now = GetTickCount64();
                if (got_audio) {
                    last_packet_tick = now;
                    std::array<float, kVizBands> raw{};
                    compute_musical_bands(ring, write_pos, sample_rate, macro_peak, raw);
                    apply_raw_bands(raw);
                } else if (now - last_packet_tick > 90) {
                    ring.fill(0.0f);
                    decay_frame(macro_peak);
                }

                WaitForSingleObject(stop_, 40);
            }

            cleanup();
            if (running_.load()) WaitForSingleObject(stop_, 250);
        }

        if (mmdev_mod) FreeLibrary(mmdev_mod);
        if (com_init) CoUninitialize();
    }
};

} // namespace sl
