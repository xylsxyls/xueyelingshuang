#include "ScreenAudio.h"
#include <algorithm>
#include <cstring>

ScreenAudio::ScreenAudio() :
m_context(),
m_loopback(),
m_microphone(),
m_contextReady(false),
m_loopbackReady(false),
m_microphoneReady(false),
m_useMicrophone(false)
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
    if (m_microphoneReady)
    {
        ma_device_uninit(&m_microphone);
        m_microphoneReady = false;
    }
    if (m_loopbackReady)
    {
        ma_device_uninit(&m_loopback);
        m_loopbackReady = false;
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

bool ScreenAudio::open(const char* outputToken, const char* inputToken, std::string& error)
{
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
#if defined(__linux__) && !defined(__ANDROID__)
    const ma_device_id* output = find(inputs, inputCount, outputToken);
    const std::string selectedOutput = outputToken ? outputToken : "";
    if (selectedOutput.size() < 8 || selectedOutput.compare(selectedOutput.size() - 8, 8, ".monitor") != 0)
    {
        error = "Playback capture must select a PulseAudio monitor source";
        return false;
    }
#else
    const ma_device_id* output = find(outputs, outputCount, outputToken);
#endif
    const ma_device_id* input = find(inputs, inputCount, inputToken);
    m_useMicrophone = inputToken && *inputToken;
    if (!output || (m_useMicrophone && !input))
    {
        error = "Selected audio device was removed; select devices again";
        return false;
    }
#if defined(__linux__) && !defined(__ANDROID__)
    ma_device_config config = ma_device_config_init(ma_device_type_capture);
#else
    ma_device_config config = ma_device_config_init(ma_device_type_loopback);
#endif
    config.capture.pDeviceID = output;
    config.capture.format = ma_format_s16;
    config.capture.channels = 2;
    config.sampleRate = 48000;
    config.periodSizeInMilliseconds = 10;
    config.dataCallback = &ScreenAudio::capture;
    config.pUserData = &m_system;
    if (ma_device_init(&m_context, &config, &m_loopback) != MA_SUCCESS)
    {
        error = "Selected backend/device does not support playback loopback capture";
        return false;
    }
    m_loopbackReady = true;
    if (m_useMicrophone)
    {
        config = ma_device_config_init(ma_device_type_capture);
        config.capture.pDeviceID = input;
        config.capture.format = ma_format_s16;
        config.capture.channels = 2;
        config.sampleRate = 48000;
        config.periodSizeInMilliseconds = 10;
        config.dataCallback = &ScreenAudio::capture;
        config.pUserData = &m_voice;
        if (ma_device_init(&m_context, &config, &m_microphone) != MA_SUCCESS)
        {
            error = "Cannot open selected microphone";
            return false;
        }
        m_microphoneReady = true;
    }
    if (ma_device_start(&m_loopback) != MA_SUCCESS ||
        (m_useMicrophone && ma_device_start(&m_microphone) != MA_SUCCESS))
    {
        error = "Cannot start recording audio devices";
        return false;
    }
    // 第二台设备启动期间已到达的PCM属于录制时钟启动之前，不能带入成品。
    m_system.discardPending();
    m_voice.discardPending();
    return true;
}

bool ScreenAudio::read(int16_t* output, size_t frames)
{
    if (!output || frames > 4800 || m_system.overflowed() || m_voice.overflowed() ||
        (m_loopbackReady && !ma_device_is_started(&m_loopback)) ||
        (m_microphoneReady && !ma_device_is_started(&m_microphone)))
    {
        return false;
    }
    m_system.read(output, frames);
    if (m_useMicrophone)
    {
        m_voice.read(m_scratch, frames);
        for (size_t index = 0; index < frames * 2; ++index)
        {
            const int value = output[index] + static_cast<int>(m_scratch[index]);
            output[index] = static_cast<int16_t>((std::max)(-32768, (std::min)(32767, value)));
        }
    }
    return true;
}