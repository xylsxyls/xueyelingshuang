#include "ScreenCaptureSource.h"
#include <algorithm>
#include <cstring>
#include <cstdlib>
#ifdef _WIN32
#include <Windows.h>
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#elif defined(LUMAPLAYER_X11_CAPTURE)
#include <xcb/xcb.h>
#elif defined(__APPLE__)
#include <TargetConditionals.h>
#include <AvailabilityMacros.h>
#if !TARGET_OS_IPHONE
#include <CoreGraphics/CoreGraphics.h>
#endif
#endif

ScreenCaptureSource::ScreenCaptureSource() :
m_options(),
m_hostOpened(false),
m_root(0),
m_desktop(nullptr),
m_memory(nullptr),
m_bitmap(nullptr),
m_previous(nullptr),
m_pixels(nullptr)
{

}

ScreenCaptureSource::~ScreenCaptureSource()
{
    if (m_hostOpened)
    {
        m_options.m_source->m_close(m_options.m_source->m_context);
    }
#ifdef _WIN32
    if (m_previous && m_previous != HGDI_ERROR)
    {
        SelectObject(static_cast<HDC>(m_memory), static_cast<HGDIOBJ>(m_previous));
    }
    if (m_bitmap)
    {
        DeleteObject(static_cast<HBITMAP>(m_bitmap));
    }
    if (m_memory)
    {
        DeleteDC(static_cast<HDC>(m_memory));
    }
    if (m_desktop)
    {
        ReleaseDC(nullptr, static_cast<HDC>(m_desktop));
    }
#elif defined(LUMAPLAYER_X11_CAPTURE)
    if (m_desktop)
    {
        xcb_disconnect(static_cast<xcb_connection_t*>(m_desktop));
    }
#endif
}

bool ScreenCaptureSource::open(const LumaPlayerCoreCScreenOptions& options, const LumaPlayerCoreCScreenOptionsEx* multi, std::string& error)
{
    m_options = options;
    m_channels[0] = !multi || (options.m_outputDevice && *options.m_outputDevice);
    m_channels[1] = options.m_microphoneDevice && *options.m_microphoneDevice;
    for (int i = 0; i < 2; ++i)
    {
        m_channels[i + 2] = multi && multi->m_extraMicrophones[i] && *multi->m_extraMicrophones[i];
    }
    if (options.m_source)
    {
        const LumaPlayerCoreCScreenSource& source = *options.m_source;
        if (source.m_size != sizeof(source) || (source.m_version != 1 && !(source.m_version == 2 && multi)) ||
            (source.m_version == 1 && (m_channels[2] || m_channels[3])) || !source.m_open ||
            !source.m_video || !source.m_audio || !source.m_close)
        {
            error = "Invalid authorized capture source";
            return false;
        }
        m_buffer.resize(static_cast<size_t>(options.m_width) * options.m_height * 4);
        char detail[1024] = {};
        m_hostOpened = true;
        const bool result = source.m_open(source.m_context, &options, detail, sizeof(detail)) == 1;
        detail[sizeof(detail) - 1] = 0;
        if (!result)
        {
            error = *detail ? detail : "Capture authorization or source initialization failed";
        }
        return result;
    }
#ifdef _WIN32
    m_desktop = GetDC(nullptr);
    m_memory = m_desktop ? CreateCompatibleDC(static_cast<HDC>(m_desktop)) : nullptr;
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = options.m_width;
    info.bmiHeader.biHeight = -options.m_height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    m_bitmap = m_memory ? CreateDIBSection(static_cast<HDC>(m_memory), &info, DIB_RGB_COLORS, &m_pixels, nullptr, 0) : nullptr;
    m_previous = m_bitmap ? SelectObject(static_cast<HDC>(m_memory), static_cast<HBITMAP>(m_bitmap)) : nullptr;
    if (m_pixels && m_previous && m_previous != HGDI_ERROR)
    {
        return true;
    }
    error = "Cannot allocate desktop capture surface";
#elif defined(LUMAPLAYER_X11_CAPTURE)
    const char* wayland = std::getenv("WAYLAND_DISPLAY");
    if (wayland && *wayland)
    {
        error = "Wayland requires an authorized portal/PipeWire capture source";
        return false;
    }
    int screenIndex = 0;
    xcb_connection_t* connection = xcb_connect(nullptr, &screenIndex);
    m_desktop = connection;
    if (!connection || xcb_connection_has_error(connection))
    {
        error = "Cannot open X11 capture connection";
        return false;
    }
    const xcb_setup_t* setup = xcb_get_setup(connection);
    xcb_screen_iterator_t screens = xcb_setup_roots_iterator(setup);
    for (int index = 0; index < screenIndex && screens.rem; ++index)
    {
        xcb_screen_next(&screens);
    }
    if (!screens.rem || setup->image_byte_order != XCB_IMAGE_ORDER_LSB_FIRST)
    {
        error = "Unsupported X11 capture screen or byte order";
        return false;
    }
    const xcb_screen_t& screen = *screens.data;
    bool pixels = false;
    for (xcb_format_iterator_t format = xcb_setup_pixmap_formats_iterator(setup); format.rem; xcb_format_next(&format))
    {
        if (format.data->depth == screen.root_depth && format.data->bits_per_pixel == 32 && format.data->scanline_pad == 32)
        {
            pixels = true;
        }
    }
    bool colors = false;
    for (xcb_depth_iterator_t depth = xcb_screen_allowed_depths_iterator(&screen); depth.rem; xcb_depth_next(&depth))
    {
        for (xcb_visualtype_iterator_t visual = xcb_depth_visuals_iterator(depth.data); visual.rem; xcb_visualtype_next(&visual))
        {
            if (visual.data->visual_id == screen.root_visual && visual.data->_class == XCB_VISUAL_CLASS_TRUE_COLOR &&
                visual.data->red_mask == 0xff0000 && visual.data->green_mask == 0xff00 && visual.data->blue_mask == 0xff)
            {
                colors = true;
            }
        }
    }
    if (!pixels || !colors)
    {
        error = "Unsupported X11 pixel format; provide a BGRA capture source";
        return false;
    }
    m_root = screen.root;
    m_buffer.resize(static_cast<size_t>(options.m_width) * options.m_height * 4);
    return true;
#elif defined(__APPLE__) && !TARGET_OS_IPHONE && MAC_OS_X_VERSION_MAX_ALLOWED < 150000
    m_buffer.resize(static_cast<size_t>(options.m_width) * options.m_height * 4);
    return true;
#else
    error = "This platform requires an authorized screen source (MediaProjection, ReplayKit, ScreenCaptureKit or portal)";
#endif
    return false;
}

int ScreenCaptureSource::read(const unsigned char*& pixels, std::string& error)
{
    pixels = nullptr;
    if (m_hostOpened)
    {
        char detail[1024] = {};
        const int result = m_options.m_source->m_video(m_options.m_source->m_context,
            m_buffer.data(), m_buffer.size(), detail, sizeof(detail));
        detail[sizeof(detail) - 1] = 0;
        if (result < 0 || result > 1)
        {
            error = *detail ? detail : "Authorized screen source stopped";
            return -1;
        }
        pixels = result == 1 ? m_buffer.data() : nullptr;
        return result;
    }
#ifdef _WIN32
    const int left = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    if (m_options.m_x < left || m_options.m_y < top ||
        static_cast<int64_t>(m_options.m_x) + m_options.m_width > static_cast<int64_t>(left) + GetSystemMetrics(SM_CXVIRTUALSCREEN) ||
        static_cast<int64_t>(m_options.m_y) + m_options.m_height > static_cast<int64_t>(top) + GetSystemMetrics(SM_CYVIRTUALSCREEN) ||
        !BitBlt(static_cast<HDC>(m_memory), 0, 0, m_options.m_width, m_options.m_height,
            static_cast<HDC>(m_desktop), m_options.m_x, m_options.m_y, SRCCOPY | CAPTUREBLT))
    {
        error = "Desktop capture failed or display layout changed";
        return -1;
    }
    pixels = static_cast<const unsigned char*>(m_pixels);
#elif defined(LUMAPLAYER_X11_CAPTURE)
    if (m_options.m_x < 0 || m_options.m_y < 0 || m_options.m_x > INT16_MAX || m_options.m_y > INT16_MAX)
    {
        error = "Capture origin is outside X11 coordinate limits";
        return -1;
    }
    xcb_connection_t* connection = static_cast<xcb_connection_t*>(m_desktop);
    xcb_generic_error_t* failure = nullptr;
    // 使用独立XCB连接取得错误回执，不安装进程级Xlib错误处理器，不影响Qt。
    const xcb_get_image_cookie_t request = xcb_get_image(connection, XCB_IMAGE_FORMAT_Z_PIXMAP, m_root,
        static_cast<int16_t>(m_options.m_x), static_cast<int16_t>(m_options.m_y),
        static_cast<uint16_t>(m_options.m_width), static_cast<uint16_t>(m_options.m_height), UINT32_MAX);
    xcb_get_image_reply_t* frame = xcb_get_image_reply(connection, request, &failure);
    const bool valid = frame && !failure && !xcb_connection_has_error(connection) &&
        xcb_get_image_data_length(frame) >= 0 &&
        static_cast<size_t>(xcb_get_image_data_length(frame)) == m_buffer.size();
    if (valid)
    {
        std::memcpy(m_buffer.data(), xcb_get_image_data(frame), m_buffer.size());
    }
    std::free(failure);
    std::free(frame);
    if (!valid)
    {
        error = "X11 capture failed, permission lost or display layout changed";
        return -1;
    }
    pixels = m_buffer.data();
#elif defined(__APPLE__) && !TARGET_OS_IPHONE && MAC_OS_X_VERSION_MAX_ALLOWED < 150000
    CGImageRef frame = CGWindowListCreateImage(CGRectMake(m_options.m_x, m_options.m_y,
        m_options.m_width, m_options.m_height), kCGWindowListOptionOnScreenOnly,
        kCGNullWindowID, kCGWindowImageDefault);
    if (!frame)
    {
        error = "Screen capture permission denied; use an authorized ScreenCaptureKit source";
        return -1;
    }
    CGColorSpaceRef color = CGColorSpaceCreateDeviceRGB();
    CGContextRef context = color ? CGBitmapContextCreate(m_buffer.data(), m_options.m_width, m_options.m_height,
        8, static_cast<size_t>(m_options.m_width) * 4, color, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little) : nullptr;
    if (context)
    {
        CGContextDrawImage(context, CGRectMake(0, 0, m_options.m_width, m_options.m_height), frame);
        CGContextRelease(context);
    }
    if (color)
    {
        CGColorSpaceRelease(color);
    }
    CGImageRelease(frame);
    if (!context)
    {
        error = "Cannot allocate desktop capture context";
        return -1;
    }
    pixels = m_buffer.data();
#else
    error = "No authorized screen source";
    return -1;
#endif
    return 1;
}

bool ScreenCaptureSource::audio(int16_t* output, size_t frames, std::string& error)
{
    if (!m_hostOpened || frames > 4800)
    {
        error = "Invalid capture audio request";
        return false;
    }
    int32_t mix[9600] = {};
    const LumaPlayerCoreCScreenSource& source = *m_options.m_source;
    for (int i = 0; i < 4; ++i)
    {
        if (!m_channels[i])
        {
            continue;
        }
        char detail[1024] = {};
        const int count = source.m_audio(source.m_context, i, m_voice, static_cast<uint32_t>(frames), detail, sizeof(detail));
        detail[sizeof(detail) - 1] = 0;
        if (count < 0 || static_cast<size_t>(count) > frames)
        {
            error = *detail ? detail : "Selected recording source stopped";
            return false;
        }
        for (int s = 0; s < count * 2; ++s)
        {
            mix[s] += m_voice[s];
        }
    }
    for (size_t s = 0; s < frames * 2; ++s)
    {
        output[s] = static_cast<int16_t>((std::max)(-32768, (std::min)(32767, mix[s])));
    }
    return true;
}
