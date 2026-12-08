#include "BatchPrinterLinux.h"
#if defined(__linux__) && !defined(__ANDROID__)
#include <pango/pangocairo.h>
#include <cstring>
#include <cairo-pdf.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <cups/cups.h>
#include <unistd.h>
#include <cerrno>
#include <cstdlib>
#include <algorithm>
#include <memory>

namespace
{
    typedef std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)> Surface;
    typedef std::unique_ptr<cairo_t, decltype(&cairo_destroy)> Context;
    typedef std::unique_ptr<PangoLayout, decltype(&g_object_unref)> Layout;

    void configure(PangoLayout* layout, const std::string& text, const BatchPrinterTextStyle& style)
    {
        PangoFontDescription* font = pango_font_description_new();
        pango_font_description_set_family(font, style.font.c_str());
        pango_font_description_set_absolute_size(font, style.size * PANGO_SCALE);
        pango_font_description_set_weight(font, style.bold ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL);
        pango_font_description_set_style(font, style.italic ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL);
        pango_layout_set_font_description(layout, font);
        pango_font_description_free(font);
        PangoAttrList* attributes = pango_attr_list_new();
        if (style.underline) pango_attr_list_insert(attributes, pango_attr_underline_new(PANGO_UNDERLINE_SINGLE));
        if (style.strike) pango_attr_list_insert(attributes, pango_attr_strikethrough_new(TRUE));
        pango_layout_set_attributes(layout, attributes);
        pango_attr_list_unref(attributes);
        pango_layout_set_text(layout, text.data(), static_cast<int>(text.size()));
    }

    void color(cairo_t* context, uint32_t rgb)
    {
        cairo_set_source_rgb(context, ((rgb >> 16) & 255) / 255., ((rgb >> 8) & 255) / 255., (rgb & 255) / 255.);
    }

    struct PrintFile
    {
        char path[32];
        int fd;
        PrintFile() : fd(-1)
        {
            std::strcpy(path, "/tmp/BatchPrinter-XXXXXX");
            fd = mkstemp(path);
        }
        ~PrintFile() { if (fd >= 0) { close(fd); unlink(path); } }
        static cairo_status_t append(void* data, const unsigned char* bytes, unsigned int size)
        {
            const int output = static_cast<PrintFile*>(data)->fd;
            while (size)
            {
                const ssize_t count = write(output, bytes, size);
                if (count < 0 && errno == EINTR) continue;
                if (count <= 0) return CAIRO_STATUS_WRITE_ERROR;
                size -= static_cast<unsigned int>(count);
                bytes += count;
            }
            return CAIRO_STATUS_SUCCESS;
        }
    };
}

BatchPrinterResult BatchPrinterLinux::measure(const std::string& text, const BatchPrinterTextStyle& style, double* width)
{
    Surface scratch(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1), cairo_surface_destroy);
    Context context(cairo_create(scratch.get()), cairo_destroy);
    Layout layout(pango_cairo_create_layout(context.get()), g_object_unref);
    if (!layout || cairo_status(context.get()) != CAIRO_STATUS_SUCCESS) return BatchPrinterRenderFailed;
    configure(layout.get(), text, style);
    int units = 0;
    pango_layout_get_size(layout.get(), &units, nullptr);
    *width = static_cast<double>(units) / PANGO_SCALE;
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterLinux::paint(const BatchPrinterOfficePage& source, const BatchPrinterPixelRect& rect,
    const std::atomic<bool>& cancel, BatchPrinterRenderedPage* page)
{
    BatchPrinterRenderedPage copy;
    copy.m_width = rect.m_width;
    copy.m_height = rect.m_height;
    copy.m_stride = cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, rect.m_width);
    if (copy.m_stride <= 0 || !rect.m_height || rect.m_height > SIZE_MAX / copy.m_stride)
        return BatchPrinterLimitExceeded;
    copy.m_pixels.assign(static_cast<size_t>(copy.m_stride) * rect.m_height, 255);
    Surface surface(cairo_image_surface_create_for_data(copy.m_pixels.data(), CAIRO_FORMAT_ARGB32,
        copy.m_width, copy.m_height, copy.m_stride), cairo_surface_destroy);
    Context context(cairo_create(surface.get()), cairo_destroy);
    const double scale = rect.m_width / source.width;
    cairo_scale(context.get(), scale, scale);
    Layout layout(pango_cairo_create_layout(context.get()), g_object_unref);
    if (!layout) return BatchPrinterRenderFailed;
    for (const auto& mark : source.marks)
    {
        if (cancel.load()) return BatchPrinterCanceled;
        cairo_save(context.get());
        cairo_rectangle(context.get(), mark.x, mark.y, mark.width, mark.height);
        if (mark.kind == 0)
        {
            cairo_clip(context.get());
            configure(layout.get(), mark.text, mark.style);
            color(context.get(), mark.style.color);
            cairo_move_to(context.get(), mark.x, mark.y);
            pango_cairo_show_layout(context.get(), layout.get());
        }
        else if (mark.kind == 1) { color(context.get(), mark.fill); cairo_fill(context.get()); }
        else if (mark.kind == 2)
        {
            color(context.get(), mark.style.color);
            cairo_set_line_width(context.get(), (std::max)(1.0 / scale, mark.lineWidth));
            cairo_stroke(context.get());
        }
        else return BatchPrinterUnsupportedFormat;
        cairo_restore(context.get());
    }
    cairo_surface_flush(surface.get());
    if (cairo_status(context.get()) != CAIRO_STATUS_SUCCESS) return BatchPrinterRenderFailed;
    *page = std::move(copy);
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterLinux::loadImage(const std::string& path, uint64_t budget,
    const std::atomic<bool>& cancel, BatchPrinterRenderedPage* page)
{
    int w = 0, h = 0;
    if (!gdk_pixbuf_get_file_info(path.c_str(), &w, &h)) return BatchPrinterRenderFailed;
    if (w <= 0 || h <= 0 || w > INT32_MAX / 4 || uint64_t(w) * h > (std::min)(budget, uint64_t(0x3fffffff))) return BatchPrinterLimitExceeded;
    std::unique_ptr<GdkPixbuf, decltype(&g_object_unref)> image(
        gdk_pixbuf_new_from_file_at_scale(path.c_str(), w, h, TRUE, nullptr), g_object_unref);
    if (!image || gdk_pixbuf_get_width(image.get()) != w || gdk_pixbuf_get_height(image.get()) != h)
        return BatchPrinterRenderFailed;
    BatchPrinterRenderedPage copy;
    copy.m_width = w; copy.m_height = h; copy.m_stride = w * 4; copy.m_pageCount = 1;
    copy.m_pixels.resize(size_t(copy.m_stride) * h);
    const int channels = gdk_pixbuf_get_n_channels(image.get());
    if (channels != 3 && channels != 4) return BatchPrinterRenderFailed;
    for (int y = 0; y < h; ++y)
    {
        if (cancel.load()) return BatchPrinterCanceled;
        const guchar* input = gdk_pixbuf_get_pixels(image.get()) + size_t(y) * gdk_pixbuf_get_rowstride(image.get());
        unsigned char* out = copy.m_pixels.data() + size_t(y) * copy.m_stride;
        for (int x = 0; x < w; ++x, input += channels, out += 4)
        {
            out[0] = input[2]; out[1] = input[1]; out[2] = input[0]; out[3] = channels == 4 ? input[3] : 255;
        }
    }
    *page = std::move(copy);
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterLinux::print(const BatchPrinterFileEntry& file, const BatchPrinterPrintSettings& settings,
    const BatchPrinterCoreConfig& config, const std::atomic<bool>& cancel, std::string* detail)
{
    PrintFile output;
    if (output.fd < 0) return BatchPrinterPrintFailed;
    const bool landscape = file.m_options.m_orientation == BatchPrinterLandscape;
    const double w = (landscape ? 297 : 210) * 72.0 / 25.4;
    const double h = (landscape ? 210 : 297) * 72.0 / 25.4;
    Surface pdf(cairo_pdf_surface_create_for_stream(&PrintFile::append, &output, w, h), cairo_surface_destroy);
    Context context(cairo_create(pdf.get()), cairo_destroy);
    uint32_t count = 1;
    for (uint32_t i = 0; i < count; ++i)
    {
        if (cancel.load()) return BatchPrinterCanceled;
        BatchPrinterRenderedPage page;
        BatchPrinterResult result = BatchPrinterBackend::render(file, i, 200, settings.m_color, config, cancel, &page, detail);
        if (result != BatchPrinterSuccess) return result;
        if (!i) count = page.m_pageCount;
        if (!count || count > 10000 || page.m_pageCount != count) return BatchPrinterRenderFailed;
        Surface bitmap(cairo_image_surface_create_for_data(page.m_pixels.data(), CAIRO_FORMAT_RGB24,
            page.m_width, page.m_height, page.m_stride), cairo_surface_destroy);
        cairo_save(context.get());
        cairo_scale(context.get(), w / page.m_width, h / page.m_height);
        cairo_set_source_surface(context.get(), bitmap.get(), 0, 0);
        cairo_paint(context.get());
        cairo_restore(context.get());
        cairo_show_page(context.get());
        cairo_surface_finish(bitmap.get());
        if (cairo_status(context.get()) != CAIRO_STATUS_SUCCESS) return BatchPrinterPrintFailed;
    }
    cairo_surface_finish(pdf.get());
    if (cairo_surface_status(pdf.get()) != CAIRO_STATUS_SUCCESS) return BatchPrinterPrintFailed;
    if (cancel.load()) return BatchPrinterCanceled;
    cups_option_t* options = nullptr;
    int optionCount = 0;
    const std::string copies = std::to_string(file.m_options.m_copies);
    optionCount = cupsAddOption("copies", copies.c_str(), optionCount, &options);
    const char* sides = settings.m_duplex == BatchPrinterSimplex ? "one-sided" :
        (settings.m_duplex == BatchPrinterDuplexLongEdge ? "two-sided-long-edge" : "two-sided-short-edge");
    optionCount = cupsAddOption("sides", sides, optionCount, &options);
    optionCount = cupsAddOption("media", "iso_a4_210x297mm", optionCount, &options);
    optionCount = cupsAddOption("print-color-mode", settings.m_color ? "color" : "monochrome",
        optionCount, &options);
    const int job = cupsPrintFile(settings.m_printerId.c_str(), output.path,
        file.m_info.m_name.c_str(), optionCount, options);
    cupsFreeOptions(optionCount, options);
    if (job <= 0)
    {
        *detail = cupsLastErrorString();
        return BatchPrinterPrintFailed;
    }
    *detail = "Submitted job=" + std::to_string(job);
    return BatchPrinterSuccess;
}
#endif