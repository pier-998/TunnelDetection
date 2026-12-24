#pragma once
#include <chrono>
#include <thread>

// ED1 稳定版。A、B 分别使用 R7 常开触点，只有完整的短长或长短组合有效。
namespace ED1Cover {
constexpr unsigned char r7 = 0x80;
constexpr int shortMs = 180;
constexpr int gapMs = 180;
constexpr int longMs = 420;
constexpr int frameMs = shortMs + gapMs + longMs;
constexpr int spacingMs = 150; // 上一帧回读完成后，同一路再次发码的最小间隔
constexpr int settleMs = 40;
constexpr int pollMs = 15;
constexpr int maxReads = 6;
constexpr int strokeSeconds = 15;
constexpr int afterFrameMs = strokeSeconds * 1000 + 3000;
constexpr int budgetSeconds = 21; // 保留原自动模式的提前量
static_assert(settleMs + (maxReads - 1) * pollMs < shortMs, "Insufficient verification window");

struct Clock {
    using Time = std::chrono::steady_clock::time_point;
    Time now() const { return std::chrono::steady_clock::now(); }
    void waitUntil(Time target) const {
        if (target > now()) std::this_thread::sleep_until(target);
    }
};

enum class Fault { None, Write, Read, Mismatch, Late, NotIdle, Unstable, Exception };
struct Check {
    Fault fault = Fault::None;
    unsigned char expected = 0, actual = 0;
    int reads = 0, readErrors = 0;
    bool haveActual = false;
};
struct Report {
    int step = 0; // 1..4 依次为第一次吸合、释放、第二次吸合、释放。6 初始占用，7 初始读取。
    Check check;
    Check release;
    bool recovery = false;
    int attempts[4] = {};
    int transientErrors[4] = {};
    int periods[3] = {};
};

using Ms = std::chrono::milliseconds;

// 每次只写一次。等待板卡更新，再要求连续两次读到完整的目标字节。
// 遇到短暂读错、旧值或抖动只重复读取，禁止重发吸合边沿。
template<class Timer, class Read, class Write>
Check setAndVerify(unsigned char value, Timer& timer, Read& readPort, Write& writePort)
{
    Check c;
    c.expected = value;
    if (!writePort(value)) { c.fault = Fault::Write; return c; }
    timer.waitUntil(timer.now() + Ms(settleMs));
    int good = 0;
    for (int i = 0; i < maxReads; ++i) {
        if (i) timer.waitUntil(timer.now() + Ms(pollMs));
        ++c.reads;
        unsigned char actual = 0;
        if (!readPort(actual)) {
            ++c.readErrors;
            good = 0;
            continue;
        }
        c.haveActual = true;
        c.actual = actual;
        good = actual == value ? good + 1 : 0;
        if (good == 2) return c;
    }
    c.fault = c.readErrors == c.reads ? Fault::Read :
              c.actual == value ? Fault::Unstable : Fault::Mismatch;
    return c;
}

// 初始读失败时不能猜测其他位，必须在读到两个连续相同的端口值后再操作。
template<class Timer, class Read, class Write>
Report transmit(bool open, unsigned char lights, Timer& timer, Read readPort, Write writePort)
{
    Report r;
    unsigned char port = 0;
    bool previous = false, stable = false;
    r.step = 7;
    for (int i = 0; i < maxReads; ++i) {
        if (i) timer.waitUntil(timer.now() + Ms(pollMs));
        unsigned char actual = 0;
        ++r.check.reads;
        if (!readPort(actual)) {
            ++r.check.readErrors;
            previous = false;
            continue;
        }
        r.check.haveActual = true;
        r.check.actual = actual;
        if (previous && port == actual) { stable = true; break; }
        port = actual;
        previous = true;
    }
    if (!stable) {
        r.check.fault = r.check.haveActual ? Fault::Unstable : Fault::Read;
        return r;
    }
    lights &= 0x7b; // R2、R7 不属于照明
    const auto idle = static_cast<unsigned char>((port & r7) ? (port & ~r7) :
                                              (open ? (port | lights) : (port & ~lights)));
    const auto active = static_cast<unsigned char>(idle | r7);
    const int durations[] = { open ? shortMs : longMs, gapMs, open ? longMs : shortMs };
    auto recover = [&]() {
        r.recovery = true;
        // 只允许重试释放，不能自动重发会让推杆动作的指令。
        for (int attempt = 0; attempt < 2; ++attempt) {
            try { r.release = setAndVerify(idle, timer, readPort, writePort); }
            catch (...) { r.release.fault = Fault::Exception; }
            if (r.release.fault == Fault::None) break;
            if (!attempt) timer.waitUntil(timer.now() + Ms(30));
        }
    };
    if (port & r7) {
        r.step = 6;
        r.check.fault = Fault::NotIdle;
        recover();
        return r;
    }
    try {
        for (int i = 0; i < 4; ++i) {
            r.step = i + 1;
            const auto edge = timer.now();
            r.check = setAndVerify(i % 2 ? idle : active, timer, readPort, writePort);
            r.attempts[i] = r.check.reads;
            r.transientErrors[i] = r.check.readErrors;
            if (r.check.fault != Fault::None) { recover(); return r; }
            if (i == 3) break;
            // 回读耗时包含在脉宽内。每段独立计时，避免把上一段的延迟转嫁给下一段。
            timer.waitUntil(edge + Ms(durations[i]));
            const auto elapsed = timer.now() - edge;
            r.periods[i] = static_cast<int>(std::chrono::duration_cast<Ms>(elapsed).count());
            if (elapsed > Ms(durations[i] + 40)) {
                r.check.fault = Fault::Late;
                recover();
                return r;
            }
        }
    } catch (...) {
        r.check.fault = Fault::Exception;
        recover();
        return r;
    }
    r.step = 0;
    return r;
}
}
