#pragma once
// Чистая логика буфера, без Geode: можно тестировать на ПК.
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

namespace mb {

struct Event {
    int64_t tick;
    int button;
    bool down;
    bool p2;               // к какому игроку макроса относится
    bool isPlayer1 = true; // исходный аргумент handleButton
};

class Buffer {
    struct Queued { Event ev; int64_t pressedAt; };
    std::vector<bool> m_used;
    std::vector<Queued> m_queue;
public:
    std::vector<Event> macro;

    void setMacro(std::vector<Event> events) { macro = std::move(events); reset(); }
    void reset() { m_used.assign(macro.size(), false); m_queue.clear(); }

    // true  -> отдать нажатие игре сейчас
    // false -> нажатие отложено, вернётся из due()
    bool onInput(Event in, int window, bool inRange) {
        Queued const* last = nullptr;
        for (auto const& q : m_queue)
            if (q.ev.button == in.button && q.ev.p2 == in.p2) last = &q;

        int best = -1;
        int64_t bestDist = window + 1;
        for (size_t i = 0; inRange && i < macro.size(); ++i) {
            auto const& m = macro[i];
            if (m_used[i] || m.button != in.button || m.p2 != in.p2 || m.down != in.down) continue;
            auto dist = std::llabs(m.tick - in.tick);
            if (dist < bestDist) { best = static_cast<int>(i); bestDist = dist; }
        }

        int64_t target = in.tick;
        if (best >= 0) {
            m_used[best] = true;
            target = std::max(target, macro[best].tick); // в прошлое сдвинуть нельзя
        }
        if (last) {
            // предыдущее событие этой кнопки ещё ждёт: сохраняем порядок,
            // а без пары в макросе - и длительность удержания
            int64_t keep = best >= 0 ? target : last->ev.tick + (in.tick - last->pressedAt);
            target = std::max(keep, last->ev.tick + 1);
        }
        if (target <= in.tick) return true;

        Event out = in;
        out.tick = target;
        m_queue.push_back({out, in.tick});
        return false;
    }

    std::vector<Event> due(int64_t now) {
        std::vector<Event> out;
        std::erase_if(m_queue, [&](Queued const& q) {
            if (q.ev.tick > now) return false;
            out.push_back(q.ev);
            return true;
        });
        std::stable_sort(out.begin(), out.end(),
            [](Event const& a, Event const& b) { return a.tick < b.tick; });
        return out;
    }
};

}
