#include "ScreenAudio.h"
#include <algorithm>
#include <cstring>

ScreenAudio::ScreenAudio() :
m_context(),
m_contextReady(false)
{

}

ScreenAudio::~ScreenAudio()
{
    stop();
    if (m_contextReady)
    {
        ma_context_uninit(&m_context);
    }
}

void ScreenAudio::stop()
{
    for (int i = 0; i < 4; ++i)
    {
        if (m_tracks[i] && m_tracks[i]->m_ready)
        {
            ma_device_uninit(&m_tracks[i]->m_device);
            m_tracks[i]->m_ready = false;
        }
    }
}

std::string ScreenAudio::token(const ma_device_id& id)
{
#if defined(__linux__) && !defined(__ANDROID__)
    // PulseAudio设备名即稳定标识，不把整个union内存或枚举索引作为身份。
    return std::string(id.pulse);
#else
    // WASAPI只编码有效标识，不把union未使用区域或填充字节当作身份。
    size_t length = 0;
    while (length < sizeof(id.wasapi) / sizeof(id.wasapi[0]) && id.wasapi[length] != 0)
    {
        ++length;
    }
    const size_t count = length * sizeof(id.wasapi[0]);
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>(id.wasapi);
    const char digits[] = "0123456789abcdef";
    std::string result(count * 2, '0');
    for (size_t index = 0; index < count; ++index)
    {
        result[index * 2] = digits[bytes[index] >> 4];
        result[index * 2 + 1] = digits[bytes[index] & 15];
    }
    return result;
#endif
}

const ma_device_id* ScreenAudio::find(ma_device_info* devices, ma_uint32 count, const char* selected)
{
    if (!selected || !*selected)
    {
        return nullptr;
    }
    for (ma_uint32 index = 0; index < count; ++index)
    {
        if (token(devices[index].id) == selected)
        {
            return &devices[index].id;
        }
    }
    return nullptr;
}

int32_t ScreenAudio::enumerate(LumaPlayerCoreCCaptureDeviceCallback callback, void* user)
{
    if (!callback)
    {
        return LumaPlayerCoreResultInvalidParam;
    }
    ScreenAudio audio;
#if defined(_WIN32)
    const ma_backend backend = ma_backend_wasapi;
#elif defined(__linux__) && !defined(__ANDROID__)
    const ma_backend backend = ma_backend_pulseaudio;
#else
    const ma_backend backend = ma_backend_null;
    return LumaPlayerCoreResultOpenFailed;
#endif
    if (ma_context_init(&backend, 1, nullptr, &audio.m_context) != MA_SUCCESS)
    {
        return LumaPlayerCoreResultOpenFailed;
    }
    audio.m_contextReady = true;
    ma_device_info* outputs = nullptr;
    ma_device_info* inputs = nullptr;
    ma_uint32 outputCount = 0;
    ma_uint32 inputCount = 0;
    if (ma_context_get_devices(&audio.m_context, &outputs, &outputCount, &inputs, &inputCount) != MA_SUCCESS)
    {
        return LumaPlayerCoreResultOpenFailed;
    }
#if defined(__linux__) && !defined(__ANDROID__)
    // 枚举真实monitor源，不从默认扬声器录音冒充用户选择的设备。
    for (ma_uint32 index = 0; index < inputCount; ++index)
    {
        const std::string id = token(inputs[index].id);
        const bool monitor = id.size() >= 8 && id.compare(id.size() - 8, 8, ".monitor") == 0;
        callback(monitor ? 0 : 1, id.c_str(), inputs[index].name, user);
    }
#else
    for (ma_uint32 index = 0; index < outputCount; ++index)
    {
        const std::string id = token(outputs[index].id);
        callback(0, id.c_str(), outputs[index].name, user);
    }
    for (ma_uint32 index = 0; index < inputCount; ++index)
    {
        const std::string id = token(inputs[index].id);
        callback(1, id.c_str(), inputs[index].name, user);
    }
#endif
    return LumaPlayerCoreResultSuccess;
}

void ScreenAudio::capture(ma_device* device, void*, const void* input, ma_uint32 frames)
{
    static_cast<ScreenAudioBuffer*>(device->pUserData)->push(static_cast<const int16_t*>(input), frames);
}

bool ScreenAudio::open(const char* const (&devices)[4], std::string& error)
{
    bool any = false;
    for (int i = 0; i < 4; ++i)
    {
        any = any || (devices[i] && *devices[i]);
    }
    if (!any)
    {
        return true;
    }
#if defined(_WIN32)
    const ma_backend backend = ma_backend_wasapi;
#elif defined(__linux__) && !defined(__ANDROID__)
    const ma_backend backend = ma_backend_pulseaudio;
#else
    const ma_backend backend = ma_backend_null;
    error = "Playback capture requires an authorized native audio source on this platform";
    return false;
#endif
    if (ma_context_init(&backend, 1, nullptr, &m_context) != MA_SUCCESS)
    {
        error = "Cannot initialize recording audio backend";
        return false;
    }
    m_contextReady = true;
    ma_device_info* outputs = nullptr;
    ma_device_info* inputs = nullptr;
    ma_uint32 outputCount = 0;
    ma_uint32 inputCount = 0;
    if (ma_context_get_devices(&m_context, &outputs, &outputCount, &inputs, &inputCount) != MA_SUCCESS)
    {
        error = "Cannot enumerate recording devices";
        return false;
    }
    for (int i = 0; i < 4; ++i)
    {
        if (!devices[i] || !*devices[i])
        {
            continue;
        }
        ma_device_type type = ma_device_type_capture;
        const ma_device_id* id = nullptr;
#if defined(__linux__) && !defined(__ANDROID__)
        const std::string name(devices[i]);
        const bool monitor = name.size() >= 8 && name.compare(name.size() - 8, 8, ".monitor") == 0;
        if (monitor == (i == 0))
        {
            id = find(inputs, inputCount, devices[i]);
        }
#else
        type = i == 0 ? ma_device_type_loopback : ma_device_type_capture;
        id = i == 0 ? find(outputs, outputCount, devices[i]) : find(inputs, inputCount, devices[i]);
#endif
        if (!id)
        {
            error = "Selected recording device is unavailable";
            return false;
        }
        m_tracks[i].reset(new Track());
        Track& track = *m_tracks[i];
        ma_device_config config = ma_device_config_init(type);
        config.capture.pDeviceID = id;
        config.capture.format = ma_format_s16;
        config.capture.channels = 2;
        config.sampleRate = 48000;
        config.periodSizeInMilliseconds = 10;
        config.dataCallback = &ScreenAudio::capture;
        config.pUserData = &track.m_buffer;
        if (ma_device_init(&m_context, &config, &track.m_device) != MA_SUCCESS)
        {
            error = i == 0 ? "Cannot open selected playback loopback" : "Cannot open selected microphone";
            return false;
        }
        track.m_ready = true;
    }
    for (int i = 0; i < 4; ++i)
    {
        if (m_tracks[i] && ma_device_start(&m_tracks[i]->m_device) != MA_SUCCESS)
        {
            error = "Cannot start selected recording device";
            return false;
        }
    }
    for (int i = 0; i < 4; ++i)
    {
        if (m_tracks[i])
        {
            m_tracks[i]->m_buffer.discardPending();
        }
    }
    return true;
}

bool ScreenAudio::read(int16_t* output, size_t frames)
{
    if (!output || frames > 4800)
    {
        return false;
    }
    int32_t mix[9600] = {};
    for (int i = 0; i < 4; ++i)
    {
        if (!m_tracks[i])
        {
            continue;
        }
        Track& track = *m_tracks[i];
        if (track.m_buffer.overflowed() || (track.m_ready && !ma_device_is_started(&track.m_device)))
        {
            return false;
        }
        track.m_buffer.read(output, frames);
        for (size_t s = 0; s < frames * 2; ++s)
        {
            mix[s] += output[s];
        }
    }
    for (size_t s = 0; s < frames * 2; ++s)
    {
        output[s] = static_cast<int16_t>((std::max)(-32768, (std::min)(32767, mix[s])));
    }
    return true;
}
