#include "lixteen/fab/pdf_merger.h"

#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace lixteen::fab
{

namespace
{

struct RawPdfObject
{
    int         orig_id = 0;
    std::string body;  // everything between "<id> 0 obj" and "endobj"
    bool        is_catalog = false;
    bool        is_pages   = false;
    bool        is_page    = false;
    bool        is_outline = false;
};

struct ParsedPdfDoc
{
    std::vector<RawPdfObject> objects;
    std::vector<int>          ordered_page_ids;
};

bool IsWs(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\0';
}

bool IsDelim(char c)
{
    return IsWs(c) || c == '(' || c == ')' || c == '<' || c == '>' ||
           c == '[' || c == ']' || c == '{' || c == '}' || c == '/' || c == '%';
}

// Find "stream" keyword outside comments/strings and return range [streamStart, endstreamEnd]
bool FindStreamSpan(const std::string& aBody, size_t& aStreamStart, size_t& aEndstreamEnd)
{
    size_t pos = 0;
    while ((pos = aBody.find("stream", pos)) != std::string::npos)
    {
        const bool leftOk = (pos == 0 || IsDelim(aBody[pos - 1]));
        const size_t after = pos + 6;
        const bool rightOk = (after < aBody.size() && (aBody[after] == '\n' || aBody[after] == '\r'));
        if (leftOk && rightOk)
        {
            // Check not "endstream"
            if (pos >= 3 && aBody.compare(pos - 3, 9, "endstream") == 0)
            {
                pos += 6;
                continue;
            }
            const size_t endPos = aBody.rfind("endstream");
            if (endPos != std::string::npos && endPos >= after)
            {
                aStreamStart  = pos;
                aEndstreamEnd = endPos + 9;
                return true;
            }
        }
        pos += 6;
    }
    return false;
}

bool HasDictToken(const std::string& aText, const std::string& aKey, const std::string& aVal)
{
    size_t pos = 0;
    while ((pos = aText.find(aKey, pos)) != std::string::npos)
    {
        size_t p = pos + aKey.size();
        while (p < aText.size() && IsWs(aText[p]))
            ++p;
        if (p + aVal.size() <= aText.size() && aText.compare(p, aVal.size(), aVal) == 0)
        {
            const size_t after = p + aVal.size();
            if (after >= aText.size() || IsDelim(aText[after]))
                return true;
        }
        pos += aKey.size();
    }
    return false;
}

std::vector<int> ParseKidsRefs(const std::string& aBody)
{
    std::vector<int> ids;
    const size_t kidsPos = aBody.find("/Kids");
    if (kidsPos == std::string::npos)
        return ids;
    const size_t lb = aBody.find('[', kidsPos);
    const size_t rb = (lb != std::string::npos) ? aBody.find(']', lb) : std::string::npos;
    if (lb == std::string::npos || rb == std::string::npos)
        return ids;

    const std::string arr = aBody.substr(lb + 1, rb - lb - 1);
    size_t p = 0;
    while (p < arr.size())
    {
        while (p < arr.size() && !std::isdigit(static_cast<unsigned char>(arr[p])))
            ++p;
        if (p >= arr.size())
            break;
        size_t numStart = p;
        while (p < arr.size() && std::isdigit(static_cast<unsigned char>(arr[p])))
            ++p;
        const int id = std::stoi(arr.substr(numStart, p - numStart));
        // Skip "0 R"
        while (p < arr.size() && IsWs(arr[p])) ++p;
        if (p < arr.size() && arr[p] == '0')
        {
            ++p;
            while (p < arr.size() && IsWs(arr[p])) ++p;
            if (p < arr.size() && arr[p] == 'R')
            {
                ++p;
                ids.push_back(id);
            }
        }
    }
    return ids;
}

bool ParsePdfDocument(const std::string& aBytes, ParsedPdfDoc& aOut, std::string& aErr)
{
    if (aBytes.size() < 8 || aBytes.compare(0, 5, "%PDF-") != 0)
    {
        aErr = "输入文件不是有效的 PDF 文件。";
        return false;
    }

    size_t pos = 0;
    while (pos < aBytes.size())
    {
        // Advance to start of line or after whitespace
        while (pos < aBytes.size() && IsWs(aBytes[pos]))
            ++pos;
        if (pos >= aBytes.size())
            break;

        // Stop at xref table
        if (aBytes.compare(pos, 4, "xref") == 0 && (pos + 4 >= aBytes.size() || IsWs(aBytes[pos + 4])))
            break;

        // Skip comments
        if (aBytes[pos] == '%')
        {
            const size_t nl = aBytes.find('\n', pos);
            pos             = (nl == std::string::npos) ? aBytes.size() : nl + 1;
            continue;
        }

        // Try parsing "<num> 0 obj"
        if (std::isdigit(static_cast<unsigned char>(aBytes[pos])))
        {
            size_t p = pos;
            while (p < aBytes.size() && std::isdigit(static_cast<unsigned char>(aBytes[p])))
                ++p;
            const int objId = std::stoi(aBytes.substr(pos, p - pos));

            size_t q = p;
            while (q < aBytes.size() && (aBytes[q] == ' ' || aBytes[q] == '\t')) ++q;
            if (q < aBytes.size() && aBytes[q] == '0')
            {
                ++q;
                while (q < aBytes.size() && (aBytes[q] == ' ' || aBytes[q] == '\t')) ++q;
                if (q + 3 <= aBytes.size() && aBytes.compare(q, 3, "obj") == 0 &&
                    (q + 3 >= aBytes.size() || IsDelim(aBytes[q + 3])))
                {
                    const size_t bodyStart = q + 3;
                    size_t       scan      = bodyStart;
                    size_t       bodyEnd   = std::string::npos;

                    // Scan carefully past stream...endstream so binary payloads never trick endobj detection
                    while (scan < aBytes.size())
                    {
                        const size_t nextEndObj = aBytes.find("endobj", scan);
                        if (nextEndObj == std::string::npos)
                            break;

                        // Check if there is a "stream" keyword before nextEndObj
                        size_t nextStream = aBytes.find("stream", scan);
                        bool   foundRealStream = false;
                        while (nextStream != std::string::npos && nextStream < nextEndObj)
                        {
                            const bool leftOk  = (nextStream == 0 || IsDelim(aBytes[nextStream - 1]));
                            const bool notEnd  = !(nextStream >= 3 && aBytes.compare(nextStream - 3, 9, "endstream") == 0);
                            const size_t after = nextStream + 6;
                            const bool rightOk = (after < aBytes.size() && (aBytes[after] == '\n' || aBytes[after] == '\r'));
                            if (leftOk && notEnd && rightOk)
                            {
                                foundRealStream = true;
                                break;
                            }
                            nextStream = aBytes.find("stream", nextStream + 6);
                        }

                        if (foundRealStream)
                        {
                            const size_t endStr = aBytes.find("endstream", nextStream + 6);
                            if (endStr == std::string::npos)
                                break;
                            scan = endStr + 9;
                            continue;
                        }

                        const bool leftOk  = (nextEndObj == 0 || IsDelim(aBytes[nextEndObj - 1]));
                        const bool rightOk = (nextEndObj + 6 >= aBytes.size() || IsDelim(aBytes[nextEndObj + 6]));
                        if (leftOk && rightOk)
                        {
                            bodyEnd = nextEndObj;
                            break;
                        }
                        scan = nextEndObj + 6;
                    }

                    if (bodyEnd != std::string::npos)
                    {
                        RawPdfObject obj;
                        obj.orig_id = objId;
                        obj.body    = aBytes.substr(bodyStart, bodyEnd - bodyStart);

                        size_t s0 = 0, s1 = 0;
                        const std::string headerPart =
                            FindStreamSpan(obj.body, s0, s1) ? obj.body.substr(0, s0) : obj.body;

                        obj.is_catalog = HasDictToken(headerPart, "/Type", "/Catalog");
                        obj.is_pages   = HasDictToken(headerPart, "/Type", "/Pages");
                        obj.is_page    = HasDictToken(headerPart, "/Type", "/Page");
                        obj.is_outline = HasDictToken(headerPart, "/Type", "/Outlines");

                        if (obj.is_pages)
                        {
                            auto kids = ParseKidsRefs(headerPart);
                            aOut.ordered_page_ids.insert(aOut.ordered_page_ids.end(), kids.begin(), kids.end());
                        }

                        aOut.objects.push_back(std::move(obj));
                        pos = bodyEnd + 6;
                        continue;
                    }
                }
            }
        }

        // Skip unrecognized line
        const size_t nl = aBytes.find('\n', pos);
        pos             = (nl == std::string::npos) ? aBytes.size() : nl + 1;
    }

    if (aOut.ordered_page_ids.empty())
    {
        for (const auto& obj : aOut.objects)
        {
            if (obj.is_page)
                aOut.ordered_page_ids.push_back(obj.orig_id);
        }
    }

    if (aOut.ordered_page_ids.empty())
    {
        aErr = "未在源 PDF 中解析到有效页面对象。";
        return false;
    }
    return true;
}

std::string RemapTextRefs(const std::string&                    aSegment,
                          const std::unordered_map<int, int>&   aIdMap,
                          bool                                  aRewritePageParent,
                          int                                   aUnifiedPagesId)
{
    std::string out;
    out.reserve(aSegment.size() + 32);

    size_t i = 0;
    int    parenDepth = 0;
    while (i < aSegment.size())
    {
        const char c = aSegment[i];
        // Respect PDF literal strings (...) so we never rewrite numbers inside titles/text!
        if (c == '(')
        {
            ++parenDepth;
            out.push_back(c);
            ++i;
            continue;
        }
        if (parenDepth > 0)
        {
            if (c == '\\' && i + 1 < aSegment.size())
            {
                out.push_back(c);
                out.push_back(aSegment[i + 1]);
                i += 2;
                continue;
            }
            if (c == ')')
                --parenDepth;
            out.push_back(c);
            ++i;
            continue;
        }

        // Optionally rewrite "/Parent <old> 0 R" on /Type /Page objects
        if (aRewritePageParent && aSegment.compare(i, 7, "/Parent") == 0 &&
            (i + 7 >= aSegment.size() || IsDelim(aSegment[i + 7])))
        {
            size_t p = i + 7;
            while (p < aSegment.size() && IsWs(aSegment[p])) ++p;
            if (p < aSegment.size() && std::isdigit(static_cast<unsigned char>(aSegment[p])))
            {
                while (p < aSegment.size() && std::isdigit(static_cast<unsigned char>(aSegment[p]))) ++p;
                while (p < aSegment.size() && IsWs(aSegment[p])) ++p;
                if (p < aSegment.size() && aSegment[p] == '0')
                {
                    ++p;
                    while (p < aSegment.size() && IsWs(aSegment[p])) ++p;
                    if (p < aSegment.size() && aSegment[p] == 'R' &&
                        (p + 1 >= aSegment.size() || IsDelim(aSegment[p + 1])))
                    {
                        out += "/Parent " + std::to_string(aUnifiedPagesId) + " 0 R";
                        i = p + 1;
                        continue;
                    }
                }
            }
        }

        // Check for indirect reference "<num> 0 R"
        if (std::isdigit(static_cast<unsigned char>(c)) && (i == 0 || IsDelim(aSegment[i - 1])))
        {
            size_t p = i;
            while (p < aSegment.size() && std::isdigit(static_cast<unsigned char>(aSegment[p]))) ++p;
            const size_t numEnd = p;
            if (p < aSegment.size() && IsWs(aSegment[p]))
            {
                while (p < aSegment.size() && IsWs(aSegment[p])) ++p;
                if (p < aSegment.size() && aSegment[p] == '0' &&
                    p + 1 < aSegment.size() && IsWs(aSegment[p + 1]))
                {
                    ++p;
                    while (p < aSegment.size() && IsWs(aSegment[p])) ++p;
                    if (p < aSegment.size() && aSegment[p] == 'R' &&
                        (p + 1 >= aSegment.size() || IsDelim(aSegment[p + 1])))
                    {
                        const int oldId = std::stoi(aSegment.substr(i, numEnd - i));
                        auto      it    = aIdMap.find(oldId);
                        const int newId = (it != aIdMap.end()) ? it->second : oldId;
                        out += std::to_string(newId) + " 0 R";
                        i = p + 1;
                        continue;
                    }
                }
            }
        }

        out.push_back(c);
        ++i;
    }
    return out;
}

std::string RemapObjectBody(const std::string&                  aBody,
                            const std::unordered_map<int, int>& aIdMap,
                            bool                                aIsPage,
                            int                                 aUnifiedPagesId)
{
    size_t s0 = 0, s1 = 0;
    if (FindStreamSpan(aBody, s0, s1))
    {
        return RemapTextRefs(aBody.substr(0, s0), aIdMap, aIsPage, aUnifiedPagesId) +
               aBody.substr(s0, s1 - s0) +
               RemapTextRefs(aBody.substr(s1), aIdMap, false, aUnifiedPagesId);
    }
    return RemapTextRefs(aBody, aIdMap, aIsPage, aUnifiedPagesId);
}

}  // namespace

bool MergePdfFiles(const std::vector<std::filesystem::path>& aInputFiles,
                   const std::filesystem::path&              aOutputFile,
                   std::string*                              aOutError,
                   int*                                      aOutPages)
{
    if (aOutError) aOutError->clear();
    if (aOutPages) *aOutPages = 0;

    if (aInputFiles.empty())
    {
        if (aOutError) *aOutError = "没有可合并的输入 PDF 文件。";
        return false;
    }

    if (aInputFiles.size() == 1)
    {
        std::error_code ec;
        if (aOutputFile.has_parent_path())
            std::filesystem::create_directories(aOutputFile.parent_path(), ec);
        if (aInputFiles[0] != aOutputFile)
        {
            std::filesystem::copy_file(aInputFiles[0], aOutputFile,
                                       std::filesystem::copy_options::overwrite_existing, ec);
            if (ec)
            {
                if (aOutError) *aOutError = "复制 PDF 文件失败：" + ec.message();
                return false;
            }
        }
        return true;
    }

    std::vector<ParsedPdfDoc> docs;
    docs.reserve(aInputFiles.size());
    for (const auto& path : aInputFiles)
    {
        std::ifstream ifs(path, std::ios::binary);
        if (!ifs)
        {
            if (aOutError) *aOutError = "无法读取源 PDF 文件。";
            return false;
        }
        std::string bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        ParsedPdfDoc doc;
        std::string  err;
        if (!ParsePdfDocument(bytes, doc, err))
        {
            if (aOutError) *aOutError = err;
            return false;
        }
        docs.push_back(std::move(doc));
    }

    constexpr int kCatalogId = 1;
    constexpr int kPagesId   = 2;
    int           nextId     = 3;

    struct EmittedObj
    {
        int         new_id = 0;
        std::string body;
    };

    std::vector<EmittedObj> emitted;
    std::vector<int>        mergedPageIds;

    for (const ParsedPdfDoc& doc : docs)
    {
        std::unordered_map<int, int> idMap;
        std::unordered_set<int>      pageOrigSet;
        for (const auto& obj : doc.objects)
        {
            if (obj.is_catalog || obj.is_pages || obj.is_outline)
                continue;
            const int assigned = nextId++;
            idMap[obj.orig_id] = assigned;
            if (obj.is_page)
                pageOrigSet.insert(obj.orig_id);
        }

        for (int origPid : doc.ordered_page_ids)
        {
            if (auto it = idMap.find(origPid); it != idMap.end() && pageOrigSet.count(origPid) > 0)
                mergedPageIds.push_back(it->second);
        }

        for (const auto& obj : doc.objects)
        {
            if (obj.is_catalog || obj.is_pages || obj.is_outline)
                continue;
            EmittedObj e;
            e.new_id = idMap[obj.orig_id];
            e.body   = RemapObjectBody(obj.body, idMap, obj.is_page, kPagesId);
            emitted.push_back(std::move(e));
        }
    }

    if (mergedPageIds.empty())
    {
        if (aOutError) *aOutError = "合并后未包含任何有效 PDF 页面。";
        return false;
    }

    std::error_code ec;
    if (aOutputFile.has_parent_path())
        std::filesystem::create_directories(aOutputFile.parent_path(), ec);

    std::ofstream ofs(aOutputFile, std::ios::binary | std::ios::trunc);
    if (!ofs)
    {
        if (aOutError) *aOutError = "无法写入合并后的目标 PDF 文件。";
        return false;
    }

    const int totalObjs = nextId;  // IDs 1 .. nextId-1
    std::vector<size_t> offsets(static_cast<size_t>(totalObjs), 0);

    std::ostringstream out;
    out << "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";

    auto writeObj = [&](int aId, const std::string& aBody)
    {
        offsets[static_cast<size_t>(aId)] = static_cast<size_t>(out.tellp());
        out << aId << " 0 obj" << aBody << "endobj\n";
    };

    writeObj(kCatalogId, "\n<<\n/Type /Catalog\n/Pages " + std::to_string(kPagesId) + " 0 R\n>>\n");

    std::ostringstream kidsSs;
    kidsSs << "\n<<\n/Type /Pages\n/Kids [";
    for (size_t i = 0; i < mergedPageIds.size(); ++i)
    {
        if (i > 0) kidsSs << ' ';
        kidsSs << mergedPageIds[i] << " 0 R";
    }
    kidsSs << "]\n/Count " << mergedPageIds.size() << "\n>>\n";
    writeObj(kPagesId, kidsSs.str());

    for (const auto& e : emitted)
    {
        writeObj(e.new_id, e.body);
    }

    const size_t xrefPos = static_cast<size_t>(out.tellp());
    out << "xref\n0 " << totalObjs << "\n";
    out << "0000000000 65535 f \n";
    for (int id = 1; id < totalObjs; ++id)
    {
        char line[32]{};
        std::snprintf(line, sizeof(line), "%010zu 00000 n \n", offsets[static_cast<size_t>(id)]);
        out << line;
    }
    out << "trailer\n<<\n/Size " << totalObjs << "\n/Root " << kCatalogId << " 0 R\n>>\n";
    out << "startxref\n" << xrefPos << "\n%%EOF\n";

    const std::string finalBytes = out.str();
    ofs.write(finalBytes.data(), static_cast<std::streamsize>(finalBytes.size()));
    ofs.close();

    if (!ofs)
    {
        if (aOutError) *aOutError = "写入合并后的 PDF 文件时发生 I/O 错误。";
        return false;
    }

    if (aOutPages)
        *aOutPages = static_cast<int>(mergedPageIds.size());
    return true;
}

}  // namespace lixteen::fab
