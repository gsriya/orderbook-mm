// Market-making simulation on top of the order book.
//
// A hidden fair value follows a random walk. Background traders post and cancel
// limit orders around the visible mid; a fraction of market orders are "informed"
// (they trade in the direction the fair value is about to move).
// Our market maker quotes one bid and one ask and re-quotes every few events.
//
// Strategies compared (same flow, same seeds):
//   naive    - symmetric quotes at mid +/- half spread
//   skew     - quotes shifted against inventory (sell more eagerly when long)
//   skew+tox - skew, plus widen the spread when recent order flow is one-sided
//
// PnL is marked to the fair value at the end. Markout = fair value 50 events after
// each of our fills, minus the fill price (signed): negative means adverse selection.
#include <cmath>
#include <cstdio>
#include <deque>
#include <random>
#include <string>
#include <vector>

#include "ob/order_book.hpp"

using namespace ob;

struct Params {
    std::string name;
    double half_spread;   // ticks
    double skew;          // ticks per lot of inventory
    double tox_widen;     // extra ticks per unit of |order-flow imbalance|
};

struct Result {
    double pnl, max_abs_inv, fills, markout, inv_rms;
};

static Result run(const Params& prm, uint64_t seed, int steps = 200000) {
    const Price P = 4096;
    const OrderId MM_BID = 0, MM_ASK = 1;              // our ids are re-used per quote
    OrderBook book(P, static_cast<std::size_t>(steps) * 2 + 16);
    std::mt19937_64 rng(seed);
    std::uniform_real_distribution<double> u(0, 1);
    std::geometric_distribution<int> away(0.4);
    std::vector<Fill> fills;
    std::vector<OrderId> live;
    OrderId next = 16;
    double fair = P / 2.0;
    long inv = 0;
    double cash = 0;
    double max_abs = 0;
    double inv_sq = 0;
    long n_fills = 0;
    std::deque<int> flow;                              // signs of recent market orders
    int flow_sum = 0;
    struct Pending { int when; int sign; double price; };
    std::deque<Pending> markouts;
    double mk_sum = 0;
    long mk_n = 0;
    // Fair-value path generated up front (separate RNG) so informed traders can
    // trade on its real future moves.
    std::vector<double> path(steps + 11);
    {
        std::mt19937_64 prng(seed * 7919 + 1);
        std::normal_distribution<double> step(0, 0.15);
        path[0] = P / 2.0;
        for (std::size_t k = 1; k < path.size(); ++k) path[k] = path[k - 1] + step(prng);
    }

    auto on_fills = [&](const std::vector<Fill>& fs, int t) {
        for (const Fill& f : fs) {
            int sign = 0;
            if (f.maker == MM_BID) sign = +1;          // we bought
            else if (f.maker == MM_ASK) sign = -1;     // we sold
            if (!sign) continue;
            inv += sign * f.qty;
            cash -= sign * static_cast<double>(f.qty) * f.price;
            ++n_fills;
            markouts.push_back({t + 50, sign, static_cast<double>(f.price)});
        }
    };

    for (int t = 0; t < steps; ++t) {
        fair = path[t];
        while (!markouts.empty() && markouts.front().when <= t) {
            auto m = markouts.front();
            markouts.pop_front();
            mk_sum += m.sign * (fair - m.price);
            ++mk_n;
        }

        // Re-quote every 5 events.
        if (t % 5 == 0) {
            book.cancel(MM_BID);
            book.cancel(MM_ASK);
            Price bb = book.best_bid(), ba = book.best_ask();
            double mid = (bb >= 0 && ba < P) ? 0.5 * (bb + ba) : fair;
            double imb = flow.empty() ? 0.0 : static_cast<double>(flow_sum) / flow.size();
            double hs = prm.half_spread + prm.tox_widen * std::fabs(imb);
            double centre = mid - prm.skew * inv;
            Price bid = static_cast<Price>(std::floor(centre - hs));
            Price ask = static_cast<Price>(std::ceil(centre + hs));
            if (ask <= bid) ask = bid + 1;
            fills.clear();
            if (inv < 50 && bid > 0) book.add_limit(MM_BID, Side::Buy, std::min(bid, ba - 1), 2, fills);
            if (inv > -50 && ask < P) book.add_limit(MM_ASK, Side::Sell, std::max(ask, bb + 1), 2, fills);
            on_fills(fills, t);
        }

        double r = u(rng);
        fills.clear();
        if (r < 0.50) {                                // background limit order near fair value
            Side s = u(rng) < 0.5 ? Side::Buy : Side::Sell;
            int off = away(rng);
            Price p = s == Side::Buy ? static_cast<Price>(std::floor(fair)) - off
                                     : static_cast<Price>(std::ceil(fair)) + off;
            if (p > 0 && p < P) {
                book.add_limit(next, s, p, 1 + static_cast<int>(u(rng) * 5), fills);
                live.push_back(next++);
            }
        } else if (r < 0.62) {                         // market order; 30% informed
            bool informed = u(rng) < 0.30;
            int sign;
            if (informed) sign = path[t + 10] > fair ? +1 : -1;   // knows the next 10 steps
            else sign = u(rng) < 0.5 ? +1 : -1;
            book.add_market(next++, sign > 0 ? Side::Buy : Side::Sell, 1 + static_cast<int>(u(rng) * 3), fills);
            flow.push_back(sign);
            flow_sum += sign;
            if (flow.size() > 20) { flow_sum -= flow.front(); flow.pop_front(); }
        } else if (!live.empty()) {                    // cancel a background order
            std::size_t k = static_cast<std::size_t>(u(rng) * live.size());
            book.cancel(live[k]);
            live[k] = live.back();
            live.pop_back();
        }
        on_fills(fills, t);
        max_abs = std::max(max_abs, std::fabs(static_cast<double>(inv)));
        inv_sq += static_cast<double>(inv) * inv;
    }
    double pnl = cash + inv * fair;
    return {pnl, max_abs, static_cast<double>(n_fills), mk_n ? mk_sum / mk_n : 0.0, std::sqrt(inv_sq / steps)};
}

int main() {
    std::vector<Params> strategies = {
        {"naive", 1.0, 0.0, 0.0},
        {"skew 0.1", 1.0, 0.1, 0.0},
        {"skew 0.3", 1.0, 0.3, 0.0},
        {"tox only", 1.0, 0.0, 3.0},
        {"skew 0.3 + tox", 1.0, 0.3, 3.0},
    };
    const int seeds = 10;
    std::printf("{\n  \"seeds\": %d,\n  \"steps_per_seed\": 200000,\n  \"strategies\": {\n", seeds);
    for (std::size_t si = 0; si < strategies.size(); ++si) {
        double s_pnl = 0, s_pnl2 = 0, s_inv = 0, s_fill = 0, s_mk = 0, s_rms = 0;
        for (int s = 1; s <= seeds; ++s) {
            Result r = run(strategies[si], static_cast<uint64_t>(s));
            s_pnl += r.pnl; s_pnl2 += r.pnl * r.pnl; s_inv += r.max_abs_inv;
            s_fill += r.fills; s_mk += r.markout; s_rms += r.inv_rms;
        }
        double m = s_pnl / seeds, sd = std::sqrt(std::max(0.0, s_pnl2 / seeds - m * m));
        std::printf("    \"%s\": {\"pnl_mean\": %.1f, \"pnl_std\": %.1f, \"max_abs_inventory_mean\": %.1f, "
                    "\"inventory_rms\": %.1f, \"fills_mean\": %.0f, \"markout_per_fill_ticks\": %.3f}%s\n",
                    strategies[si].name.c_str(), m, sd, s_inv / seeds, s_rms / seeds, s_fill / seeds, s_mk / seeds,
                    si + 1 < strategies.size() ? "," : "");
    }
    std::printf("  }\n}\n");
}
