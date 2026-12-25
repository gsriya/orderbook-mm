// Deliberately simple reference book (std::map + std::list) used only to check
// the fast book in randomised differential tests. Same semantics, no tuning.
#pragma once
#include <list>
#include <map>
#include <unordered_map>
#include <vector>

#include "ob/order_book.hpp"

namespace ob {

class ReferenceBook {
public:
    explicit ReferenceBook(Price max_price) : max_price_(max_price) {}

    Qty add_limit(OrderId id, Side side, Price price, Qty qty, std::vector<Fill>& fills) {
        qty = match(id, side, price, qty, fills);
        if (qty > 0) {
            auto& lv = side == Side::Buy ? bids_[price] : asks_[price];
            lv.push_back({id, qty});
            where_[id] = {side, price};
        }
        return qty;
    }
    Qty add_market(OrderId id, Side side, Qty qty, std::vector<Fill>& fills) {
        return match(id, side, side == Side::Buy ? max_price_ - 1 : 0, qty, fills);
    }
    bool cancel(OrderId id) {
        auto it = where_.find(id);
        if (it == where_.end()) return false;
        auto& book = it->second.first == Side::Buy ? bids_ : asks_;
        auto& lv = book[it->second.second];
        for (auto o = lv.begin(); o != lv.end(); ++o)
            if (o->first == id) { lv.erase(o); break; }
        if (lv.empty()) book.erase(it->second.second);
        where_.erase(it);
        return true;
    }
    bool reduce(OrderId id, Qty new_qty) {
        auto it = where_.find(id);
        if (it == where_.end()) return false;
        if (new_qty <= 0) return cancel(id);
        auto& lv = (it->second.first == Side::Buy ? bids_ : asks_)[it->second.second];
        for (auto& o : lv)
            if (o.first == id) {
                if (new_qty >= o.second) return false;
                o.second = new_qty;
                return true;
            }
        return false;
    }
    Price best_bid() const { return bids_.empty() ? OrderBook::kNoBid : bids_.rbegin()->first; }
    Price best_ask() const { return asks_.empty() ? max_price_ : asks_.begin()->first; }
    Qty depth(Side side, Price price) const {
        const auto& book = side == Side::Buy ? bids_ : asks_;
        auto it = book.find(price);
        Qty t = 0;
        if (it != book.end()) for (auto& o : it->second) t += o.second;
        return t;
    }
    std::size_t order_count() const { return where_.size(); }

private:
    Qty match(OrderId taker, Side side, Price limit, Qty qty, std::vector<Fill>& fills) {
        auto& book = side == Side::Buy ? asks_ : bids_;
        while (qty > 0 && !book.empty()) {
            auto lvl = side == Side::Buy ? book.begin() : std::prev(book.end());
            Price p = lvl->first;
            if (side == Side::Buy ? p > limit : p < limit) break;
            auto& q = lvl->second;
            while (qty > 0 && !q.empty()) {
                auto& o = q.front();
                Qty f = std::min(o.second, qty);
                fills.push_back({o.first, taker, p, f});
                qty -= f;
                o.second -= f;
                if (o.second == 0) { where_.erase(o.first); q.pop_front(); }
            }
            if (q.empty()) book.erase(lvl);
        }
        return qty;
    }

    Price max_price_;
    std::map<Price, std::list<std::pair<OrderId, Qty>>> bids_, asks_;
    std::unordered_map<OrderId, std::pair<Side, Price>> where_;
};

}  // namespace ob
