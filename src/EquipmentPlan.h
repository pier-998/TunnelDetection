#pragma once
#include "TunnelAutomation.h"
#include <vector>
#include <string>
#include <string_view>
#include <algorithm>
#include <cstdint>

// 表格和自动状态机使用同一个顺序。反向时按大里程端降序，含嵌套区间时也能先遇先录。
namespace EquipmentPlan {
template<class Rows> void order(Rows& rows, const TunnelAutomation::Route& route)
{
    std::stable_sort(rows.begin(), rows.end(), [&](const auto& a, const auto& b) {
        if (route.entry(a) != route.entry(b))
            return route.increasing ? route.entry(a) < route.entry(b) : route.entry(a) > route.entry(b);
        if (route.exitKm(a) != route.exitKm(b))
            return route.increasing ? route.exitKm(a) > route.exitKm(b) : route.exitKm(a) < route.exitKm(b);
        return a.object_type < b.object_type;
    });
    int index = 0;
    for (auto& row : rows) row.ixh = ++index;
}

struct Group {
    std::vector<int> members;
    int lastRow = -1; // 合并范围最后一行，含中途接管前已经经过的嵌套项
    int exitRow = -1; // 组内沿行车方向最远的出口，未必是最后一行
};

struct AllTunnels {
    template<class Row> bool operator()(const Row&) const { return true; }
};

template<class Rows, class IsTunnel = AllTunnels> Group group(const Rows& rows, int first, const TunnelAutomation::Route& route,
                                 double currentKm = (std::numeric_limits<double>::quiet_NaN)(),
                                 IsTunnel isTunnel = {})
{
    Group result;
    if (first < 0 || first >= static_cast<int>(rows.size())) return result;
    result.exitRow = result.lastRow = first;
    result.members.push_back(first);
    for (int i = first + 1; i < static_cast<int>(rows.size()); ++i) {
        const auto& farthest = rows[result.exitRow];
        // 边坡、声屏障及混合设备仍按原录制窗口重叠规则，不扩大到隧道专用阈值。
        if (!route.merges(farthest, rows[i], isTunnel(farthest) && isTunnel(rows[i]))) break;
        result.lastRow = i;
        // 从长区间中途恢复时，不把早已经过的短区间计为本次录制。
        if (std::isfinite(currentKm) && route.toStop(rows[i],currentKm) <= route.afterM + TunnelAutomation::epsilonM)
            continue;
        result.members.push_back(i);
        if ((route.exitKm(rows[i]) - route.exitKm(farthest)) * route.step() > 0)
            result.exitRow = i;
    }
    return result;
}

constexpr double manualMatchLimitM = 300.0;

// 使用未经曝光偏移的点击里程。洞内距离为 0，洞外取最近洞口。
// 等距时优先接下来要进入的隧道，嵌套区间优先入口较近的一项。
template<class Rows, class IsTunnel>
int manualTunnel(const Rows& rows, const TunnelAutomation::Route& route, double km,
                 int selected, IsTunnel isTunnel)
{
    if (!std::isfinite(km)) return -1;
    constexpr double eps = TunnelAutomation::epsilonM;
    int result = -1;
    double nearest = manualMatchLimitM, bestEntry = 0;
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        if (selected >= 0 && selected != i) continue;
        const auto& row = rows[i];
        if (!isTunnel(row) || !std::isfinite(row.tunnel_startMil) || !std::isfinite(row.tunnel_endMil)
            || row.tunnel_startMil >= row.tunnel_endMil) continue;
        const double d = (std::max)(0.0, (std::max)(row.tunnel_startMil - km, km - row.tunnel_endMil)) * 1000.0;
        if (d > manualMatchLimitM + eps) continue;
        const double entryM = route.toEntry(row, km);
        if (result < 0 || d < nearest - eps || (std::abs(d - nearest) <= eps &&
            ((entryM >= 0 && bestEntry < 0) || ((entryM >= 0) == (bestEntry >= 0) &&
             std::abs(entryM) < std::abs(bestEntry))))) {
            result = i;
            nearest = d;
            bestEntry = entryM;
        }
    }
    return result;
}

template<class Rows> int finalExit(const Rows& rows, const TunnelAutomation::Route& route)
{
    int index = -1;
    for (int i = 0; i < static_cast<int>(rows.size()); ++i)
        if (index < 0 || (route.exitKm(rows[i]) - route.exitKm(rows[index])) * route.step() > 0)
            index = i;
    return index;
}

// 解析实际编号，不能用括号出现顺序代替编号。拒绝重复、缺项和非 0/1 值。
inline bool parseMap(const std::string& text, unsigned& mask)
{
    unsigned seen = 0;
    mask = 0;
    size_t pos = 0;
    auto read = [&](char token) {
        if (pos == text.size() || text[pos] != token) return false;
        ++pos;
        return true;
    };
    while (pos < text.size()) {
        if (!read('(')) return false;
        int id = 0;
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
            id = 10 * id + (text[pos++] - '0');
            if (id > 10) return false;
        }
        if (!id || !read(',')) return false;
        const unsigned bit = 1u << (id - 1);
        if (seen & bit) return false;
        seen |= bit;
        if (read('1')) mask |= bit;
        else if (!read('0')) return false;
        if (!read(')')) return false;
    }
    return seen == 0x3ffu;
}

// 返回配置节点本身。单线直接使用该设备的单线参数，双线取运行行别及车头朝向。
template<class Config>
auto cameraMap(const Config& p, std::wstring_view type, std::wstring_view track,
               std::wstring_view direction, std::wstring_view facing) -> decltype(&p.danxian)
{
    const bool tunnel = type == L"隧道";
    const bool barrier = type == L"声屏障";
    if (!tunnel && !barrier && type != L"边坡") return nullptr;
    if (track == L"单" || track == L"单线") {
        if (tunnel) return &p.danxian;
        return barrier ? &p.sheng_danxian : &p.biaopo_danxian;
    }

    // 旧边坡/声屏障表可能只填侧别或留空，仍按方向选择。其他未知值交给启动预检提示。
    const bool sideOnly = track.empty() || track == L"左" || track == L"右" ||
                          track == L"左侧" || track == L"右侧";
    if (track != L"双" && track != L"双线" && (tunnel || !sideOnly)) return nullptr;
    const bool down = direction == L"下行";
    const bool high = facing == L"大里程";
    if ((!down && direction != L"上行") || (!high && facing != L"小里程")) return nullptr;
    if (tunnel) {
        if (down) return high ? &p.shuang_xia_da : &p.shuang_xia_xiao;
        return high ? &p.shuang_shang_da : &p.shuang_shang_xiao;
    }
    if (barrier) {
        if (down) return high ? &p.sheng_xia_da : &p.sheng_xia_xiao;
        return high ? &p.sheng_shang_da : &p.sheng_shang_xiao;
    }
    if (down) return high ? &p.biaopo_xia_da : &p.biaopo_xia_xiao;
    return high ? &p.biaopo_shang_da : &p.biaopo_shang_xiao;
}
}
