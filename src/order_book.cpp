#include "ob/order_book.hpp"

#include <stdexcept>

namespace ob {

OrderBook::OrderBook(Price max_price, std::size_t max_ids)
    : max_price_(max_price), bids_(max_price), asks_(max_price), slot_of_(max_ids, -1),
      best_ask_(max_price) {
    pool_.reserve(1024);
}

int32_t OrderBook::alloc() {
    if (!free_.empty()) {
        int32_t s = free_.back();
        free_.pop_back();
        return s;
    }
    pool_.push_back(Node{});
    return static_cast<int32_t>(pool_.size() - 1);
}

void OrderBook::release(int32_t slot) {
    slot_of_[pool_[slot].id] = -1;
    free_.push_back(slot);
    --live_;
}

void OrderBook::push_back(Level& lv, int32_t slot) {
    Node& n = pool_[slot];
    n.prev = lv.tail;
    n.next = -1;
    if (lv.tail >= 0) pool_[lv.tail].next = slot; else lv.head = slot;
    lv.tail = slot;
    lv.total += n.qty;
}

void OrderBook::unlink(Level& lv, int32_t slot) {
    Node& n = pool_[slot];
    if (n.prev >= 0) pool_[n.prev].next = n.next; else lv.head = n.next;
    if (n.next >= 0) pool_[n.next].prev = n.prev; else lv.tail = n.prev;
    lv.total -= n.qty;
}

void OrderBook::fix_best_after_empty(Side side) {
    if (side == Side::Buy) {
        while (best_bid_ >= 0 && bids_[best_bid_].head < 0) --best_bid_;
    } else {
        while (best_ask_ < max_price_ && asks_[best_ask_].head < 0) ++best_ask_;
    }
}

// S is the side of the incoming (taker) order.
template <Side S>
Qty OrderBook::match(OrderId taker, Price limit, Qty qty, std::vector<Fill>& fills) {
    constexpr bool buy = (S == Side::Buy);
    while (qty > 0) {
        Price p = buy ? best_ask_ : best_bid_;
        if (buy ? (p >= max_price_ || p > limit) : (p < 0 || p < limit)) break;
        Level& lv = buy ? asks_[p] : bids_[p];
        while (qty > 0 && lv.head >= 0) {
            int32_t s = lv.head;
            Node& m = pool_[s];
            Qty q = m.qty < qty ? m.qty : qty;
            fills.push_back(Fill{m.id, taker, p, q});
            qty -= q;
            if (q == m.qty) {
                unlink(lv, s);
                release(s);
            } else {
                m.qty -= q;
                lv.total -= q;
            }
        }
        if (lv.head < 0) fix_best_after_empty(buy ? Side::Sell : Side::Buy);
    }
    return qty;
}

Qty OrderBook::add_limit(OrderId id, Side side, Price price, Qty qty, std::vector<Fill>& fills) {
    if (price < 0 || price >= max_price_ || qty <= 0) throw std::invalid_argument("bad order");
    if (id >= slot_of_.size() || slot_of_[id] >= 0) throw std::invalid_argument("bad id");
    qty = side == Side::Buy ? match<Side::Buy>(id, price, qty, fills)
                            : match<Side::Sell>(id, price, qty, fills);
    if (qty == 0) return 0;
    int32_t s = alloc();
    pool_[s] = Node{id, qty, price, side, -1, -1};
    slot_of_[id] = s;
    ++live_;
    if (side == Side::Buy) {
        push_back(bids_[price], s);
        if (price > best_bid_) best_bid_ = price;
    } else {
        push_back(asks_[price], s);
        if (price < best_ask_) best_ask_ = price;
    }
    return qty;
}

Qty OrderBook::add_market(OrderId id, Side side, Qty qty, std::vector<Fill>& fills) {
    if (qty <= 0) throw std::invalid_argument("bad qty");
    return side == Side::Buy ? match<Side::Buy>(id, max_price_ - 1, qty, fills)
                             : match<Side::Sell>(id, 0, qty, fills);
}

bool OrderBook::cancel(OrderId id) {
    if (!resting(id)) return false;
    int32_t s = slot_of_[id];
    Node& n = pool_[s];
    Level& lv = n.side == Side::Buy ? bids_[n.price] : asks_[n.price];
    Side side = n.side;
    unlink(lv, s);
    release(s);
    if (lv.head < 0) fix_best_after_empty(side);
    return true;
}

bool OrderBook::reduce(OrderId id, Qty new_qty) {
    if (!resting(id)) return false;
    if (new_qty <= 0) return cancel(id);
    Node& n = pool_[slot_of_[id]];
    if (new_qty >= n.qty) return false;   // increasing size would need to lose priority
    Level& lv = n.side == Side::Buy ? bids_[n.price] : asks_[n.price];
    lv.total -= n.qty - new_qty;
    n.qty = new_qty;
    return true;
}

Qty OrderBook::depth(Side side, Price price) const {
    if (price < 0 || price >= max_price_) return 0;
    return side == Side::Buy ? bids_[price].total : asks_[price].total;
}

Qty OrderBook::resting_qty(OrderId id) const {
    return resting(id) ? pool_[slot_of_[id]].qty : 0;
}

}  // namespace ob
