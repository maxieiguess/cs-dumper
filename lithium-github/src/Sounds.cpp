#include "Sounds.hpp"

#include <Windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmsystem.h>
#include <shlwapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

using Microsoft::WRL::ComPtr;

namespace li::sounds {
namespace {

struct Pcm {
    std::vector<int16_t> samples;
    uint32_t rate = 44100;
    uint16_t channels = 2;
};

struct Source {
    std::string name;
    std::vector<uint8_t> bytes;  // the mp4 file
    std::shared_ptr<const Pcm> pcm;  // set once decoded
};

std::mutex g_m;
std::vector<Source> g_sources;
std::map<std::string, std::unique_ptr<std::vector<uint8_t>>> g_wavs;  // never erased: PlaySound reads them asynchronously
std::thread g_decoder;

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

BOOL CALLBACK EnumEmbedded(HMODULE module, LPCWSTR, LPWSTR name, LONG_PTR) {
    if (IS_INTRESOURCE(name)) return TRUE;
    HRSRC res = FindResourceW(module, name, L"LITHIUMSOUND");
    if (!res) return TRUE;
    HGLOBAL mem = LoadResource(module, res);
    const void* data = mem ? LockResource(mem) : nullptr;
    const DWORD size = SizeofResource(module, res);
    if (!data || size == 0) return TRUE;
    Source s;
    s.name = std::filesystem::path(name).stem().string();
    for (size_t at; (at = s.name.find("%20")) != std::string::npos;) s.name.replace(at, 3, " ");  // see CMakeLists.txt
    s.name = Lower(std::move(s.name));
    s.bytes.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    g_sources.push_back(std::move(s));
    return TRUE;
}

void ScanFolder() {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(path).parent_path(), ec)) {
        if (!entry.is_regular_file(ec) || Lower(entry.path().extension().string()) != ".mp4") continue;
        const std::string name = Lower(entry.path().stem().string());
        if (std::any_of(g_sources.begin(), g_sources.end(), [&](const Source& s) { return s.name == name; })) continue;  // embedded wins
        std::ifstream in(entry.path(), std::ios::binary);
        Source s;
        s.name = name;
        s.bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        if (!s.bytes.empty() && s.bytes.size() < 64u * 1024 * 1024) g_sources.push_back(std::move(s));
    }
}

// mp4 (AAC) -> 16-bit PCM through Media Foundation; only the audio stream is read.
std::shared_ptr<const Pcm> Decode(const std::vector<uint8_t>& bytes) {
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(bytes.data(), static_cast<UINT>(bytes.size())));
    if (!stream) return nullptr;
    ComPtr<IMFByteStream> bs;
    if (FAILED(MFCreateMFByteStreamOnStream(stream.Get(), &bs))) return nullptr;
    ComPtr<IMFSourceReader> reader;
    if (FAILED(MFCreateSourceReaderFromByteStream(bs.Get(), nullptr, &reader))) return nullptr;
    reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if (FAILED(reader->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE))) return nullptr;

    ComPtr<IMFMediaType> want;
    if (FAILED(MFCreateMediaType(&want))) return nullptr;
    want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    want->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    want->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    if (FAILED(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, want.Get()))) return nullptr;
    ComPtr<IMFMediaType> got;
    if (FAILED(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, &got))) return nullptr;

    auto pcm = std::make_shared<Pcm>();
    UINT32 v = 0;
    if (SUCCEEDED(got->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &v)) && v) pcm->rate = v;
    if (SUCCEEDED(got->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &v)) && v) pcm->channels = static_cast<uint16_t>(v);

    constexpr size_t kMaxSamples = 48000u * 2 * 20;  // 20 s of stereo is plenty for a cue
    for (;;) {
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        if (FAILED(reader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr, &sample))) break;
        if (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR)) break;
        if (!sample) continue;
        ComPtr<IMFMediaBuffer> buf;
        if (FAILED(sample->ConvertToContiguousBuffer(&buf))) continue;
        BYTE* p = nullptr;
        DWORD len = 0;
        if (FAILED(buf->Lock(&p, nullptr, &len))) continue;
        const auto* s16 = reinterpret_cast<const int16_t*>(p);
        pcm->samples.insert(pcm->samples.end(), s16, s16 + len / 2);
        buf->Unlock();
        if (pcm->samples.size() > kMaxSamples) break;
    }
    if (pcm->samples.empty()) return nullptr;
    return pcm;
}

void DecodeAll() {
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    if (SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
        size_t count;
        {
            std::lock_guard lock(g_m);
            count = g_sources.size();
        }
        for (size_t i = 0; i < count; ++i) {
            std::vector<uint8_t> bytes;
            {
                std::lock_guard lock(g_m);
                bytes = g_sources[i].bytes;
            }
            auto pcm = Decode(bytes);
            std::lock_guard lock(g_m);
            g_sources[i].pcm = std::move(pcm);
        }
        MFShutdown();
    }
    if (com) CoUninitialize();
}

}  // namespace

void Init() {
    if (g_decoder.joinable()) return;
    {
        std::lock_guard lock(g_m);
        EnumResourceNamesW(nullptr, L"LITHIUMSOUND", EnumEmbedded, 0);
        ScanFolder();
        std::sort(g_sources.begin(), g_sources.end(), [](const Source& a, const Source& b) { return a.name < b.name; });
    }
    g_decoder = std::thread(DecodeAll);
    g_decoder.detach();
}

std::vector<std::string> Names() {
    std::lock_guard lock(g_m);
    std::vector<std::string> out;
    for (const Source& s : g_sources) out.push_back(s.name);
    return out;
}

bool Play(const std::string& name, float volume) {
    std::shared_ptr<const Pcm> pcm;
    {
        std::lock_guard lock(g_m);
        for (const Source& s : g_sources)
            if (s.name == name) pcm = s.pcm;
    }
    if (!pcm) return false;
    const int step = std::clamp(static_cast<int>(volume * 10.0f + 0.5f), 1, 10);
    const std::string key = name + "#" + std::to_string(step);
    const std::vector<uint8_t>* wav = nullptr;
    {
        std::lock_guard lock(g_m);
        auto& slot = g_wavs[key];
        if (!slot) {
            const float gain = static_cast<float>(step) / 10.0f;
            const uint32_t dataBytes = static_cast<uint32_t>(pcm->samples.size() * 2);
            auto w = std::make_unique<std::vector<uint8_t>>(44 + dataBytes);
            auto put32 = [&](size_t at, uint32_t v) { std::memcpy(&(*w)[at], &v, 4); };
            auto put16 = [&](size_t at, uint16_t v) { std::memcpy(&(*w)[at], &v, 2); };
            std::memcpy(&(*w)[0], "RIFF", 4);
            put32(4, 36 + dataBytes);
            std::memcpy(&(*w)[8], "WAVEfmt ", 8);
            put32(16, 16);
            put16(20, 1);
            put16(22, pcm->channels);
            put32(24, pcm->rate);
            put32(28, pcm->rate * pcm->channels * 2);
            put16(32, static_cast<uint16_t>(pcm->channels * 2));
            put16(34, 16);
            std::memcpy(&(*w)[36], "data", 4);
            put32(40, dataBytes);
            for (size_t i = 0; i < pcm->samples.size(); ++i) {
                const int16_t s = static_cast<int16_t>(std::clamp(pcm->samples[i] * gain, -32768.0f, 32767.0f));
                std::memcpy(&(*w)[44 + i * 2], &s, 2);
            }
            slot = std::move(w);
        }
        wav = slot.get();
    }
    return PlaySoundW(reinterpret_cast<LPCWSTR>(wav->data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT) != FALSE;
}

}  // namespace li::sounds
