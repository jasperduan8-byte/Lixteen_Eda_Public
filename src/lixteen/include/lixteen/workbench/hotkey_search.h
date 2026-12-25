#pragma once

#include "lixteen/util/str.h"
#include "lixteen/workbench/hotkey_keymap.h"

#include <algorithm>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::workbench
{
// Search the visible name and curated vocabulary, never action IDs or a
// concatenation of unrelated fields. Compile once per query, not per row.
class HotkeySearch
{
public:
    explicit HotkeySearch(std::string_view query)
    {
        std::istringstream input(util::ToLowerAscii(query));
        for (std::string word; input >> word;)
            words.push_back(std::move(word));
    }

    bool Empty() const { return words.empty(); }

    // Zero rejects the row. A low score is a fallback only when there are
    // no direct results for the entire query in the selected tab.
    int Score(std::string_view title, std::string_view key, std::string_view keywords,
              std::string_view description, HotkeyScope scope, std::string_view action = {}) const
    {
        if (Empty())
            return 1;

        const std::string name = util::ToLowerAscii(title);
        const std::string shortcut = util::ToLowerAscii(key);
        const std::string tags = util::ToLowerAscii(keywords);
        int total = 0;
        bool fallback = false;
        for (const auto& word : words)
        {
            int score = match(word, name, shortcut, tags, scope);
            if (!score && length(word) >= 3 && description.find(word) != std::string_view::npos
                && !ascii(word))
                score = 20;
            if (!score)
                return 0;
            // Rank the everyday command ahead of secondary operations such as
            // thermal-pad vias. IDs only rank hits, they cannot produce one.
            if (score >= Direct && score < 140)
            {
                if ((action == "pcbnew.InteractiveDrawing.via" &&
                     (word == "过孔" || word == "gk" || word == "via" || word == "打孔")) ||
                    (action == "pcbnew.InteractiveRouter.SingleTrack" &&
                     (word == "布线" || word == "走线" || word == "bx" || word == "zx" || word == "拉线")) ||
                    (action == "pcbnew.InteractiveRouter.DiffPair" && (word == "差分" || word == "cf")) ||
                    (action == "pcbnew.InteractiveDrawing.zone" &&
                     (word == "铺铜" || word == "覆铜" || word == "铜皮" || word == "pt" || word == "ft")) ||
                    (action == "pcbnew.ZoneFiller.zoneFillAll" && (word == "重铺" || word == "重灌")))
                    score = 130;
            }
            total += score;
            fallback |= score <= 30;
        }
        return fallback ? 25 : total / static_cast<int>(words.size());
    }

    static constexpr int Direct = 50;

    struct Alias { std::string_view from, to; };
    static inline constexpr Alias aliases[] = {
            {"bx","布线"},{"zx","走线"},{"拉线","布线"},{"拉线","连线"},
            {"wire","连线"},{"route","布线"},
            {"gk","过孔"},{"dk","过孔"},{"打孔","过孔"},{"via","过孔"},{"过孔","via"},
            {"hc","换层"},{"ft","覆铜"},{"ft","铜皮"},{"pt","铺铜"},{"pt","铜皮"},
            {"铺铜","覆铜"},{"铺铜","铜皮"},{"覆铜","铺铜"},{"覆铜","铜皮"},
            {"铜皮","覆铜"},{"灌铜","铺铜"},{"重铺","重灌"},{"重灌","重铺"},
            {"cf","差分"},{"dc","等长"},{"等长","调长"},{"调长","等长"},{"cl","测量"},
            {"测距","测量"},{"xz","旋转"},{"fz","复制"},{"jx","镜像"},{"yd","移动"},
            {"td","拖动"},{"dq","对齐"},{"查找","搜索"},{"搜索","查找"},{"cz","查找"},
            {"gl","高亮"},{"wl","网络"},{"bh","标号"},{"qj","器件"},{"元件","器件"},
            {"gz","规则"},{"jc","检查"},{"sc","删除"},{"sf","缩放"},{"zt","粘贴"},
            {"vialeap","跃迁"},{"jsq","计算器"},{"gnd","接地"},{"撤消","撤销"}
        };

private:
    std::vector<std::string> words;
    static bool letter(unsigned char c) { return (c >= 'a' && c <= 'z'); }
    static bool alnum(unsigned char c) { return letter(c) || (c >= '0' && c <= '9'); }
    static bool ascii(std::string_view s)
    {
        return std::all_of(s.begin(), s.end(), [](unsigned char c) { return c < 128; });
    }
    static int length(std::string_view s)
    {
        return static_cast<int>(std::count_if(s.begin(), s.end(), [](unsigned char c)
        {
            return (c & 0xc0) != 0x80;
        }));
    }
    static bool nearWord(std::string_view query, std::string_view term)
    {
        if (query.size() < 5 || term.size() < 4 || query[0] != term[0] ||
            !std::all_of(query.begin(), query.end(), letter) ||
            !std::all_of(term.begin(), term.end(), letter))
            return false;
        if (query.size() < term.size())
            std::swap(query, term);
        if (query.size() > term.size() + 1)
            return false;
        const auto i = std::mismatch(term.begin(), term.end(), query.begin()).first - term.begin();
        if (static_cast<size_t>(i) == term.size())
            return true;
        return query.substr(i + 1) == term.substr(i + (query.size() == term.size()));
    }
    static int contains(std::string_view field, std::string_view query, bool fuzzy)
    {
        if (!ascii(query))
            return field.find(query) != std::string_view::npos ? 1 : 0;
        int result = 0;
        for (size_t i = 0; i < field.size();)
        {
            if (!alnum(field[i])) { ++i; continue; }
            const size_t start = i++;
            while (i < field.size() && alnum(field[i])) ++i;
            const auto token = field.substr(start, i - start);
            if (token == query || (query.size() >= 3 && token.starts_with(query)))
                return 1;
            if (fuzzy && nearWord(query, token))
                result = -1;
        }
        return result;
    }
    static int match(std::string_view word, std::string_view name, std::string_view shortcut,
                     std::string_view tags, HotkeyScope scope)
    {
        if (word == shortcut || word == name)
            return 140;
        if (word.find('+') != word.npos || (word.size() == 1 && ascii(word)) ||
            (word.starts_with("f") && word.size() > 1 && word.find_first_not_of("0123456789", 1) == word.npos))
            return 0;
        if (word == "pcb")
            return scope == HotkeyScope::Pcb ? 80 : 0;
        if (word == "sch" || word == "原理图")
            return scope == HotkeyScope::Schematic ? 80 : 0;
        int byName = contains(name, word, true);
        if (byName > 0)
            return name.starts_with(word) ? 115 : 100;
        if (length(word) < 2)
            return 0;
        int byTag = contains(tags, word, true);
        if (byTag > 0)
            return 90;

        // Exact alias triggers only. For example, vias are not a synonym
        // for switching layers, and DRC is not a synonym for ERC.
        for (const auto& alias : aliases)
        {
            if (alias.from == word &&
                (contains(name, alias.to, false) > 0 || contains(tags, alias.to, false) > 0))
                return 70;
        }
        return byName < 0 || byTag < 0 ? 30 : 0;
    }
};
} // namespace lixteen::workbench
