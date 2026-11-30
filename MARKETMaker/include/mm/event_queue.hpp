// Discrete-event queue: the simulator's clock.
//
// Nothing happens "between" events. The simulator repeatedly pops the earliest
// event, jumps the clock to its time, and handles it. Handling an event usually
// schedules more events (e.g. a Poisson arrival schedules the next arrival).
//
// Min-heap on (time, seq). `seq` is a running counter, so two events with the
// same time come out in the order they were scheduled -> runs are reproducible.
#pragma once

#include <cstddef>
#include <cstdint>
#include <queue>
#include <vector>

#include "mm/order_book.hpp"

namespace mm {

enum class EventType {
    FairValueStep,    // advance the hidden "true" price by one time step
    NoiseLimit,       // a noise trader posts a limit order near the mid
    NoiseMarket,      // a noise trader sends a market order
    NoiseCancel,      // a noise trader's resting order times out
    InformedArrival,  // an informed trader looks for stale quotes to pick off
    StrategyTick,     // the market-making strategy refreshes its quotes
    Sample,           // record one row of the time series
};

struct Event {
    double time;        // seconds since the start of the run
    std::uint64_t seq;  // tie-breaker: scheduling order
    EventType type;
    OrderId order_id;   // only used by NoiseCancel
};

class EventQueue {
public:
    void push(double time, EventType type, OrderId order_id = 0) {
        heap_.push({time, next_seq_++, type, order_id});
    }

    // Removes and returns the earliest event. Precondition: !empty().
    Event pop() {
        Event e = heap_.top();
        heap_.pop();
        return e;
    }

    bool empty() const { return heap_.empty(); }
    std::size_t size() const { return heap_.size(); }

private:
    struct Later {  // std::priority_queue is a max-heap, so "greater" = later
        bool operator()(const Event& a, const Event& b) const {
            if (a.time != b.time) return a.time > b.time;
            return a.seq > b.seq;
        }
    };
    std::priority_queue<Event, std::vector<Event>, Later> heap_;
    std::uint64_t next_seq_ = 0;
};

}  // namespace mm
