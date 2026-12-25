// Throughput and per-operation latency of the fast book vs the reference book.
// Flow is generated up front so only book operations are timed.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>

#include "ob/flow.hpp"
#include "ob/order_book.hpp"
#include "ob/reference_book.hpp"

using namespace ob;
using clk = std::chrono::steady_clock;

template <class Book>
static double throughput(Book& book, const std::vector<Op>& ops) {
    std::vector<Fill> fills;
    fills.reserve(64);
    auto t0 = clk::now();
    for (const Op& op : ops) {
        fills.clear();
        apply(book, op, fills);
    }
    double s = std::chrono::duration<double>(clk::now() - t0).count();
    return ops.size() / s;
}

static double pct(std::vector<double>& v, double q) {
    if (v.empty()) return 0;
    std::size_t k = static_cast<std::size_t>(q * (v.size() - 1));
    std::nth_element(v.begin(), v.begin() + k, v.end());
    return v[k];
}

int main() {
    const Price P = 4096;
    const std::size_t N = 3000000;
    auto ops = make_flow(N, 42, P);

    OrderBook warm(P, N + 1);
    throughput(warm, ops);                          // warm caches / page in memory

    OrderBook fast(P, N + 1);
    double fast_ops = throughput(fast, ops);
    ReferenceBook ref(P);
    double ref_ops = throughput(ref, ops);

    // Per-op latency (includes ~20 ns of clock overhead per sample).
    OrderBook lat(P, N + 1);
    std::vector<double> by[4];
    std::vector<Fill> fills;
    fills.reserve(64);
    for (std::size_t i = 0; i < ops.size(); ++i) {
        fills.clear();
        auto t0 = clk::now();
        apply(lat, ops[i], fills);
        auto t1 = clk::now();
        by[static_cast<int>(ops[i].type)].push_back(
            std::chrono::duration<double, std::nano>(t1 - t0).count());
    }
    const char* names[4] = {"limit", "market", "cancel", "reduce"};
    std::printf("{\n  \"ops\": %zu,\n  \"fast_book_mops_per_s\": %.2f,\n  \"reference_book_mops_per_s\": %.2f,\n"
                "  \"speedup\": %.1f,\n  \"latency_ns\": {\n",
                N, fast_ops / 1e6, ref_ops / 1e6, fast_ops / ref_ops);
    for (int t = 0; t < 4; ++t) {
        std::size_t n = by[t].size();
        double p50 = pct(by[t], 0.50), p99 = pct(by[t], 0.99), p999 = pct(by[t], 0.999);
        std::printf("    \"%s\": {\"count\": %zu, \"p50\": %.0f, \"p99\": %.0f, \"p99_9\": %.0f}%s\n",
                    names[t], n, p50, p99, p999, t < 3 ? "," : "");
    }
    std::printf("  }\n}\n");
}
