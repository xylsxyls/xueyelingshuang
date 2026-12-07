#include "PdfReaderCoreExportHelper.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"

std::string PdfReaderCoreExportHelper::pageFileName(const std::string& directory,
    const std::string& prefix, int32_t page, int32_t numberWidth)
{
    return CSystem::joinPath(directory, prefix + "_" + CStringManager::Format("%0*d", numberWidth, page) + ".pdf");
}

bool PdfReaderCoreExportHelper::savePages(PdfEngine& engine, const std::wstring& outputPath,
    const std::vector<PdfEnginePageRef>& refs, std::string* errorText, bool overwrite)
{
    if (outputPath.empty())
    {
        if (errorText)
        {
            *errorText = "output path is empty";
        }
        return false;
    }
    const std::wstring temporary = outputPath + L".pdfreader-" + CStringManager::Utf8ToUnicode(CSystem::uuid()) + L".tmp";
    if (!engine.savePages(temporary, refs, errorText))
    {
        CSystem::deleteFile(temporary);
        return false;
    }
    const std::string source = CStringManager::UnicodeToUtf8(temporary);
    const std::string destination = CStringManager::UnicodeToUtf8(outputPath);
    if (!CSystem::publishFileUtf8(source.c_str(), destination.c_str(), overwrite))
    {
        if (errorText)
        {
            *errorText = !overwrite && CSystem::fileExists(outputPath) ?
                "output file already exists: " + destination + "; recovered PDF: " + source :
                "failed to replace output PDF; recovered PDF: " + source;
        }
        return false;
    }
    return true;
}