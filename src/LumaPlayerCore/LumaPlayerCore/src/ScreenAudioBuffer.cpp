#include "ScreenAudioBuffer.h"
#include <algorithm>

ScreenAudioBuffer::ScreenAudioBuffer() :
m_data(48000 * 2, 0),
m_written(0),
m_read(0),
m_overflow(false)
{

}

void ScreenAudioBuffer::push(const int16_t* input, size_t frames)
{
    const uint64_t written = m_written.load(std::memory_order_relaxed);
    const uint64_t read = m_read.load(std::memory_order_acquire);
    const size_t capacity = m_data.size() / 2;
    if (frames > capacity || written - read > capacity - frames)
    {
        m_overflow.store(true);
        return;
    }
    for (size_t index = 0; index < frames; ++index)
    {
        const size_t at = static_cast<size_t>((written + index) % capacity) * 2;
        m_data[at] = input ? input[index * 2] : 0;
        m_data[at + 1] = input ? input[index * 2 + 1] : 0;
    }
    m_written.store(written + frames, std::memory_order_release);
}

void ScreenAudioBuffer::read(int16_t* output, size_t frames)
{
    const uint64_t read = m_read.load(std::memory_order_relaxed);
    const size_t available = static_cast<size_t>((std::min<uint64_t>)(frames,
        m_written.load(std::memory_order_acquire) - read));
    for (size_t index = 0; index < frames; ++index)
    {
        const size_t at = static_cast<size_t>((read + index) % (m_data.size() / 2)) * 2;
        output[index * 2] = index < available ? m_data[at] : 0;
        output[index * 2 + 1] = index < available ? m_data[at + 1] : 0;
    }
    m_read.store(read + available, std::memory_order_release);
}

bool ScreenAudioBuffer::overflowed() const
{
    return m_overflow.load();
}

void ScreenAudioBuffer::discardPending()
{
    m_read.store(m_written.load(std::memory_order_acquire), std::memory_order_release);
}