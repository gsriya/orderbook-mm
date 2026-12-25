// Price-time priority limit order book for a single instrument.
//
// Design choices for low latency:
//  - prices are integer ticks in [0, max_price); each price level is a slot in a flat array
//  - orders live in a preallocated pool (no allocation on the hot path)
//  - each level is an intrusive doubly linked FIFO, so cancel is O(1)
//  - best bid / best ask are cached; when a level empties we scan to the next one
#pragma once
#include <cstdint>
#include <vector>

namespace ob {

enum class Side : uint8_t { Buy, Sell };
using OrderId = uint32_t;
using Price = int32_t;
using Qty = int32_t;

struct Fill {
    OrderId maker;
    OrderId taker;
    Price price;
    Qty qty;
};

class OrderBook {
public:
    static constexpr Price kNoBid = -1;

    // max_price: ticks are 0..max_price-1. max_ids: order ids must be < max_ids.
    OrderBook(Price max_price, std::size_t max_ids);

    // Matches against the opposite side, then rests any remainder. Returns resting qty.
    Qty add_limit(OrderId id, Side side, Price price, Qty qty, std::vector<Fill>& fills);
    // Matches only; never rests. Returns unfilled qty.
    Qty add_market(OrderId id, Side side, Qty qty, std::vector<Fill>& fills);
    // O(1). Returns false if the order is not resting.
    bool cancel(OrderId id);
    // Reduce quantity in place (keeps time priority). new_qty <= 0 cancels.
    bool reduce(OrderId id, Qty new_qty);

    Price best_bid() const { return best_bid_; }
    Price best_ask() const { return best_ask_; }   // == max_price when no asks
    Price max_price() const { return max_price_; }
    Qty depth(Side side, Price price) const;
    bool resting(OrderId id) const { return id < slot_of_.size() && slot_of_[id] >= 0; }
    Qty resting_qty(OrderId id) const;
    std::size_t order_count() const { return live_; }

private:
    struct Node {
        OrderId id;
        Qty qty;
        Price price;
        Side side;
        int32_t prev, next;
    };
    struct Level {
        int32_t head = -1, tail = -1;
        Qty total = 0;
    };

    template <Side S>
    Qty match(OrderId taker, Price limit, Qty qty, std::vector<Fill>& fills);
    void push_back(Level& lv, int32_t slot);
    void unlink(Level& lv, int32_t slot);
    int32_t alloc();
    void release(int32_t slot);
    void fix_best_after_empty(Side side);

    Price max_price_;
    std::vector<Level> bids_, asks_;
    std::vector<Node> pool_;
    std::vector<int32_t> free_;
    std::vector<int32_t> slot_of_;   // order id -> pool slot, -1 if not resting
    Price best_bid_ = kNoBid;
    Price best_ask_;
    std::size_t live_ = 0;
};

}  // namespace ob
