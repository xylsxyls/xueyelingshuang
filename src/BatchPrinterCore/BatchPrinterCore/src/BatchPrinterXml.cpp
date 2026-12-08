#include "BatchPrinterXml.h"
#include <stdlib.h>

std::string BatchPrinterXml::localName(const std::string& name)
{
    const size_t colon = name.find(':');
    return colon == std::string::npos ? name : name.substr(colon + 1);
}

const BatchPrinterXmlNode* BatchPrinterXmlNode::child(const std::string& local) const
{
    for (size_t index = 0; index < children.size(); ++index)
    {
        if (BatchPrinterXml::localName(children[index]->name) == local) return children[index].get();
    }
    return nullptr;
}

std::string BatchPrinterXmlNode::attr(const std::string& local, const std::string& fallback) const
{
    for (auto item = attributes.begin(); item != attributes.end(); ++item)
    {
        if (BatchPrinterXml::localName(item->first) == local) return item->second;
    }
    return fallback;
}

std::string BatchPrinterXmlNode::content() const
{
    std::string result = text;
    for (size_t index = 0; index < children.size(); ++index) result += children[index]->content();
    return result;
}

/** 识别XML语法空白
@param [in] ch 当前字节
@return 是否空白
*/
static bool XmlSpace(char ch)
{
    return ch == ' ' || ch == '\r' || ch == '\n' || ch == '\t';
}

/** 解码内置及数字实体，不解析外部实体
@param [in] input 编码字符
@param [out] output 非空解码目标
@return 是否有效
*/
static bool XmlDecode(const std::string& input, std::string* output)
{
    output->clear();
    for (size_t index = 0; index < input.size(); ++index)
    {
        if (input[index] != '&')
        {
            if (input[index] == '\0') return false;
            if (input[index] == '\r')
            {
                output->push_back('\n');
                if (index + 1 < input.size() && input[index + 1] == '\n') ++index;
            }
            else output->push_back(input[index]);
            continue;
        }
        const size_t end = input.find(';', index + 1);
        if (end == std::string::npos || end - index > 16) return false;
        const std::string entity = input.substr(index + 1, end - index - 1);
        if (entity == "amp") output->push_back('&');
        else if (entity == "lt") output->push_back('<');
        else if (entity == "gt") output->push_back('>');
        else if (entity == "quot") output->push_back('"');
        else if (entity == "apos") output->push_back('\'');
        else if (entity.size() > 1 && entity[0] == '#')
        {
            const bool hex = entity[1] == 'x';
            const size_t start = hex ? 2 : 1;
            if (start >= entity.size()) return false;
            uint32_t value = 0;
            for (size_t digitIndex = start; digitIndex < entity.size(); ++digitIndex)
            {
                const char digit = entity[digitIndex];
                const int number = digit >= '0' && digit <= '9' ? digit - '0' :
                    (hex && digit >= 'a' && digit <= 'f' ? digit - 'a' + 10 :
                    (hex && digit >= 'A' && digit <= 'F' ? digit - 'A' + 10 : -1));
                if (number < 0 || value > 0x10ffffu / (hex ? 16u : 10u)) return false;
                value = value * (hex ? 16 : 10) + number;
            }
            if (value == 0 || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff) ||
                (value < 32 && value != 9 && value != 10 && value != 13)) return false;
            if (value < 0x80) output->push_back(static_cast<char>(value));
            else if (value < 0x800)
            {
                output->push_back(static_cast<char>(0xc0 | (value >> 6)));
                output->push_back(static_cast<char>(0x80 | (value & 63)));
            }
            else if (value < 0x10000)
            {
                output->push_back(static_cast<char>(0xe0 | (value >> 12)));
                output->push_back(static_cast<char>(0x80 | ((value >> 6) & 63)));
                output->push_back(static_cast<char>(0x80 | (value & 63)));
            }
            else
            {
                output->push_back(static_cast<char>(0xf0 | (value >> 18)));
                output->push_back(static_cast<char>(0x80 | ((value >> 12) & 63)));
                output->push_back(static_cast<char>(0x80 | ((value >> 6) & 63)));
                output->push_back(static_cast<char>(0x80 | (value & 63)));
            }
        }
        else return false;
        index = end;
    }
    return true;
}

BatchPrinterResult BatchPrinterXml::parse(const std::string& input, const std::atomic<bool>& exitFlag,
    std::shared_ptr<BatchPrinterXmlNode>* root, std::string* detail)
{
    if (root == nullptr || detail == nullptr) return BatchPrinterInvalidArgument;
    root->reset();
    if (input.size() > 64u * 1024 * 1024) return BatchPrinterLimitExceeded;
    std::shared_ptr<BatchPrinterXmlNode> document(new BatchPrinterXmlNode);
    std::vector<std::shared_ptr<BatchPrinterXmlNode> > stack(1, document);
    size_t position = input.compare(0, 3, "\xef\xbb\xbf") == 0 ? 3 : 0;
    size_t nodeCount = 0;
    bool completeToken = false;
    while (position < input.size())
    {
        completeToken = false;
        if (exitFlag.load()) return BatchPrinterCanceled;
        if (++nodeCount > 200000 || stack.size() > 128) return BatchPrinterLimitExceeded;
        if (input[position] != '<')
        {
            size_t end = input.find('<', position);
            if (end == std::string::npos) end = input.size();
            std::shared_ptr<BatchPrinterXmlNode> textNode(new BatchPrinterXmlNode);
            if (!XmlDecode(input.substr(position, end - position), &textNode->text)) break;
            if (stack.size() == 1)
            {
                if (textNode->text.find_first_not_of(" \r\n\t") != std::string::npos) break;
            }
            else stack.back()->children.push_back(textNode);
            position = end;
            completeToken = true;
            continue;
        }
        if (input.compare(position, 4, "<!--") == 0)
        {
            const size_t end = input.find("-->", position + 4);
            if (end == std::string::npos) break;
            position = end + 3;
            completeToken = true;
            continue;
        }
        if (input.compare(position, 2, "<?") == 0)
        {
            const size_t end = input.find("?>", position + 2);
            if (end == std::string::npos) break;
            position = end + 2;
            completeToken = true;
            continue;
        }
        if (input.compare(position, 9, "<![CDATA[") == 0 && stack.size() > 1)
        {
            const size_t end = input.find("]]>", position + 9);
            if (end == std::string::npos) break;
            std::shared_ptr<BatchPrinterXmlNode> node(new BatchPrinterXmlNode);
            node->text = input.substr(position + 9, end - position - 9);
            stack.back()->children.push_back(node);
            position = end + 3;
            completeToken = true;
            continue;
        }
        ++position;
        const bool closing = position < input.size() && input[position] == '/';
        if (closing) ++position;
        const size_t nameStart = position;
        while (position < input.size() && !XmlSpace(input[position]) && input[position] != '>' && input[position] != '/') ++position;
        const std::string name = input.substr(nameStart, position - nameStart);
        if (name.empty() || name[0] == '!' || name.find_first_of("<=\"'&") != std::string::npos) break;
        std::shared_ptr<BatchPrinterXmlNode> node(new BatchPrinterXmlNode);
        node->name = name;
        bool valid = true;
        while (position < input.size())
        {
            while (position < input.size() && XmlSpace(input[position])) ++position;
            if (position == input.size() || input[position] == '>' || input[position] == '/') break;
            if (closing) { valid = false; break; }
            const size_t start = position;
            while (position < input.size() && !XmlSpace(input[position]) && input[position] != '=') ++position;
            const std::string key = input.substr(start, position - start);
            while (position < input.size() && XmlSpace(input[position])) ++position;
            if (key.empty() || position == input.size() || input[position++] != '=') { valid = false; break; }
            while (position < input.size() && XmlSpace(input[position])) ++position;
            if (position == input.size() || (input[position] != '\'' && input[position] != '"')) { valid = false; break; }
            const char quote = input[position++];
            const size_t end = input.find(quote, position);
            std::string value;
            if (end == std::string::npos || !XmlDecode(input.substr(position, end - position), &value) ||
                !node->attributes.insert(std::make_pair(key, value)).second) { valid = false; break; }
            position = end + 1;
        }
        if (!valid || position == input.size()) break;
        const bool empty = input[position] == '/';
        if (empty) ++position;
        if (position == input.size() || input[position++] != '>') break;
        if (closing)
        {
            if (empty || stack.size() < 2 || stack.back()->name != name) break;
            stack.pop_back();
        }
        else
        {
            stack.back()->children.push_back(node);
            if (!empty) stack.push_back(node);
        }
        completeToken = true;
    }
    if (completeToken && position == input.size() && stack.size() == 1 && document->children.size() == 1)
    {
        *root = document->children.front();
        return BatchPrinterSuccess;
    }
    *detail = "Invalid XML at byte " + std::to_string(position);
    return BatchPrinterRenderFailed;
}