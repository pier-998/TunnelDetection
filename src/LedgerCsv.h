#pragma once
#include <string>
#include <vector>
#include <map>
#include <cmath>
#include <algorithm>
#include <limits>
#include <sstream>
#include <locale>
#include <utility>

// 解码后的 CSV。允许列顺序变化、尾部空列、引号内逗号和双引号转义。
namespace LedgerCsv {
using Text = std::wstring;
struct Record {
    Text type, bureau, division, line, grade, section, number, name, code, direction, track, equipment, person;
    double low=0, high=0, centre=0, height=0;
    int length=0;
};
inline Text trim(const Text& s)
{
    const auto a = s.find_first_not_of(L" \t\r\n\ufeff\u3000");
    if (a == Text::npos) return {};
    return s.substr(a, s.find_last_not_of(L" \t\r\n\ufeff\u3000") - a + 1);
}

inline bool split(const Text& line, std::vector<Text>& cells)
{
    cells.clear();
    Text value;
    bool quoted = false, ended = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const auto c = line[i];
        if (quoted) {
            if (c != L'"') value += c;
            else if (i+1 < line.size() && line[i+1] == L'"') { value += c; ++i; }
            else { quoted = false; ended = true; }
        } else if (c == L',') {
            cells.push_back(trim(value));
            value.clear();
            ended = false;
        } else if (c == L'"') {
            if (ended || !trim(value).empty()) return false;
            quoted = true;
            value.clear();
        } else if (!ended) value += c;
        else if (c != L' ' && c != L'\t' && c != L'\r') return false;
    }
    cells.push_back(trim(value));
    return !quoted;
}

inline bool number(const Text& text, double& value)
{
    std::wistringstream input(text);
    input.imbue(std::locale::classic());
    double result = 0;
    if (!(input >> result) || !input.eof() || !std::isfinite(result) || result < 0) return false;
    value = result;
    return true;
}
inline bool km(const Text& text, double& value)
{
    if (text.empty()) return false;
    if (text.front() != L'K' && text.front() != L'k') return number(text,value);
    const auto plus = text.find(L'+');
    if (plus == Text::npos || plus <= 1) return false;
    const Text head = trim(text.substr(1, plus-1));
    double whole, metres;
    if (head.find_first_not_of(L"0123456789") != Text::npos || !number(head,whole) ||
        !number(trim(text.substr(plus+1)),metres) || metres >= 1000) return false;
    value = whole + metres/1000.0;
    return true;
}
inline Text canonical(Text s)
{
    const auto unit = s.find_first_of(L"(（");
    if (unit != Text::npos) s = trim(s.substr(0,unit));
    if (s == L"起始里程" || s == L"开始里程") return L"起点里程";
    if (s == L"终止里程" || s == L"结束里程") return L"终点里程";
    if (s == L"设备名称" || s == L"名称") return L"设备名";
    if (s == L"设备编号" || s == L"编号") return L"设备号";
    if (s == L"线路名称" || s == L"线名") return L"线名";
    if (s == L"区间") return L"所在区间";
    if (s == L"长度") return L"全长";
    if (s == L"单双线") return L"线别";
    return s;
}

// 单个文件只允许一种设备类型。调用方校验整批文件后再更新当前任务。
inline Text parse(const Text& text, std::vector<Record>& result)
{
    std::wistringstream input(text);
    std::map<Text,size_t> columns;
    std::vector<Record> parsed;
    std::vector<Text> cells;
    Text line;
    int lineNo = 0;
    while (std::getline(input,line)) {
        const Text prefix = L"第" + std::to_wstring(++lineNo) + L"行，";
        if (!split(line,cells)) return prefix + L"引号不匹配或字段内含换行。";
        if (std::all_of(cells.begin(),cells.end(),[](const Text& v){return v.empty();})) continue;
        if (columns.empty()) {
            if (cells.size()==2 && cells[1].empty() && (cells[0]==L"sep=" || cells[0]==L"SEP=")) continue;
            for (size_t i=0; i<cells.size(); ++i) {
                const auto key = canonical(cells[i]);
                if (!key.empty() && !columns.emplace(key,i).second) return prefix + L"重复列名“" + key + L"”。";
            }
            for (const auto* key : {L"设备类型",L"起点里程",L"终点里程"})
                if (!columns.count(key)) return prefix + L"缺少“" + key + L"”列。";
            continue;
        }
        auto field = [&](const Text& key) -> Text {
            auto it = columns.find(key);
            return it != columns.end() && it->second < cells.size() ? cells[it->second] : Text{};
        };
        Record r;
        r.type = field(L"设备类型");
        if (r.type != L"隧道" && r.type != L"边坡" && r.type != L"声屏障")
            return prefix + L"设备类型应为隧道、边坡或声屏障。";
        if (!parsed.empty() && parsed.front().type != r.type) return prefix + L"一个文件中含多种设备类型，请按类型分表。";
        if (!km(field(L"起点里程"),r.low) || !km(field(L"终点里程"),r.high) ||
            r.low == r.high || (std::max)(r.low,r.high) > (std::numeric_limits<int>::max)()/1000.0)
            return prefix + L"请核对起点、终点里程，应为两个不同的公里数或 K123+456 格式。";
        if (r.low > r.high) std::swap(r.low,r.high);
        if (!km(field(L"中心里程"),r.centre) || r.centre < r.low || r.centre > r.high)
            r.centre = (r.low+r.high)*0.5;
        double length;
        if (!number(field(L"全长"),length) || length <= 0 || length > (std::numeric_limits<int>::max)())
            length = (r.high-r.low)*1000.0;
        r.length = static_cast<int>(std::round(length));
        number(field(L"高度"),r.height);
        r.bureau=field(L"路局"); r.division=field(L"段名"); r.line=field(L"线名");
        r.grade=field(L"线路等级"); r.section=field(L"所在区间");
        r.number=field(L"设备号"); r.name=field(L"设备名"); r.code=field(L"设备编码");
        r.direction=field(L"行别"); r.track=field(L"线别");
        if (r.track.empty()) r.track=field(L"侧别");
        r.equipment=field(L"检测设备"); r.person=field(L"检测人员");
        if (r.number.empty()) r.number=field(L"序号");
        if (r.number.empty()) r.number=std::to_wstring(parsed.size()+1);
        if (r.name.empty()) r.name=r.type+std::to_wstring(std::llround(1000*r.low));
        parsed.push_back(std::move(r));
    }
    if (parsed.empty()) return L"没有可加载的数据行。";
    result.swap(parsed);
    return {};
}
}
