// Synthetic order flow around a mid price: limit adds (mostly near the touch),
// cancels of random live orders, and market orders. Deterministic given a seed.
#pragma once
#include <cmath>
#include <random>
#include <vector>

#include "ob/order_book.hpp"

namespace ob {

enum class OpType : uint8_t { Limit, Market, Cancel, Reduce };

struct Op {
    OpType type;
    OrderId id;
    Side side;
    Price price;
    Qty qty;
};

inline std::vector<Op> make_flow(std::size_t n, uint64_t seed, Price max_price,
                                 double p_limit = 0.55, double p_market = 0.10,
                                 double p_cancel = 0.30) {
    std::mt19937_64 rng(seed);
    std::uniform_real_distribution<double> u(0, 1);
    std::geometric_distribution<int> away(0.35);     // ticks behind the touch
    std::uniform_int_distribution<int> size(1, 10);
    std::vector<Op> ops;
    ops.reserve(n);
    std::vector<OrderId> live;
    double mid = max_price / 2.0;
    OrderId next = 0;
    for (std::size_t i = 0; i < n; ++i) {
        mid += (u(rng) - 0.5) * 0.2;                   // slow random walk
        if (mid < 50) mid = 50;
        if (mid > max_price - 50) mid = max_price - 50;
        double r = u(rng);
        if (r < p_limit || live.empty()) {
            Side s = u(rng) < 0.5 ? Side::Buy : Side::Sell;
            int off = away(rng) - 1;                    // -1 means "crosses by a tick"
            Price p = s == Side::Buy ? static_cast<Price>(std::floor(mid)) - off
                                     : static_cast<Price>(std::ceil(mid)) + off;
            ops.push_back({OpType::Limit, next, s, p, size(rng)});
            live.push_back(next++);
        } else if (r < p_limit + p_market) {
            ops.push_back({OpType::Market, next++, u(rng) < 0.5 ? Side::Buy : Side::Sell, 0, size(rng)});
        } else if (r < p_limit + p_market + p_cancel) {
            std::size_t k = std::uniform_int_distribution<std::size_t>(0, live.size() - 1)(rng);
            ops.push_back({OpType::Cancel, live[k], Side::Buy, 0, 0});
            live[k] = live.back();
            live.pop_back();
        } else {
            std::size_t k = std::uniform_int_distribution<std::size_t>(0, live.size() - 1)(rng);
            ops.push_back({OpType::Reduce, live[k], Side::Buy, 0, size(rng) / 2});
        }
    }
    return ops;
}

// Applies one op to any book type with the OrderBook interface.
template <class Book>
inline void apply(Book& book, const Op& op, std::vector<Fill>& fills) {
    switch (op.type) {
        case OpType::Limit: book.add_limit(op.id, op.side, op.price, op.qty, fills); break;
        case OpType::Market: book.add_market(op.id, op.side, op.qty, fills); break;
        case OpType::Cancel: book.cancel(op.id); break;
        case OpType::Reduce: book.reduce(op.id, op.qty); break;
    }
}

}  // namespace ob
