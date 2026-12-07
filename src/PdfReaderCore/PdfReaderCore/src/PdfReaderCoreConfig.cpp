#include "PdfReaderCoreConfig.h"
#include <cmath>

PdfReaderCoreConfig::PdfReaderCoreConfig() :
m_maxRenderPixels(64000000), m_exportNumberWidth(3), m_maxPageDimensionPoints(1000000.0)
{

}

bool PdfReaderCoreConfig::isValid() const
{
    return m_maxRenderPixels > 0 && m_maxRenderPixels <= 268435456 &&
        m_exportNumberWidth >= 1 && m_exportNumberWidth <= 9 &&
        std::isfinite(m_maxPageDimensionPoints) && m_maxPageDimensionPoints > 0 && m_maxPageDimensionPoints <= 1000000.0;
}